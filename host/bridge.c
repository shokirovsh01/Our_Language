/* Optional, single-threaded CLI backend. Only the compiled dispatch table
 * is callable. No source, module or attribute names are evaluated. */
#include <Python.h>
#include "vm_internal.h"
#include "collection_roots.h"
#include "zyron/collection.h"
#include "zyron/conversion.h"

static const char services[] = {
#include "stdlib.inc"
};

static PyObject *dispatch;

static void shutdown_host(void)
{
    Py_CLEAR(dispatch);
    Py_FinalizeEx();
}

static bool init_host(void)
{
    if (dispatch) return true;
    if (!Py_IsInitialized()) {
        PyConfig config;
        PyConfig_InitIsolatedConfig(&config);
        config.site_import = 0;
        PyStatus status = Py_InitializeFromConfig(&config);
        PyConfig_Clear(&config);
        if (PyStatus_Exception(status)) return false;
        atexit(shutdown_host);
    }
    PyObject *scope = PyDict_New();
    if (!scope) return false;
    PyObject *ok = PyRun_String(services, Py_file_input, scope, scope);
    if (ok) {
        dispatch = PyDict_GetItemString(scope, "API");
        Py_XINCREF(dispatch);
        Py_DECREF(ok);
    }
    Py_DECREF(scope);
    return dispatch != NULL;
}

static PyObject *to_host(ZyValue v, unsigned depth, size_t *budget)
{
    if (depth > 32 || !*budget) return NULL;
    --*budget;
    switch (v.tag) {
    case ZY_VALUE_NIL: Py_RETURN_NONE;
    case ZY_VALUE_LOGIC: return PyBool_FromLong(v.as.logic);
    case ZY_VALUE_WHOLE: return PyLong_FromLongLong(v.as.whole);
    case ZY_VALUE_REAL: return PyFloat_FromDouble(v.as.real);
    case ZY_VALUE_RUNE: return PyUnicode_FromOrdinal((int)v.as.rune);
    case ZY_VALUE_OCTET: return PyLong_FromLong(v.as.octet);
    case ZY_VALUE_OBJECT: break;
    default: return NULL;
    }
    ZyObjectKind kind = zy_object_kind(v);
    if (kind == ZY_OBJ_TEXT) {
        const ZyText *s = zy_text_view(v);
        return PyUnicode_FromStringAndSize(s->bytes, (Py_ssize_t)s->length);
    }
    if (kind != ZY_OBJ_LIST && kind != ZY_OBJ_MAP) return NULL;
    void *data = zy_gc_collection_data(v.as.object);
    bool map = kind == ZY_OBJ_MAP;
    PyObject *result = map ? PyDict_New() : PyList_New(0);
    if (!result) return NULL;
    ZyCollCursor cursor = {0};
    size_t size = map ? zy_map_length(data) : zy_list_length(data);
    for (size_t i = 0; i < size; i++) {
        const void *key = NULL, *item = NULL;
        ZyCollStatus status = map ? zy_map_next(data, &cursor, &key, &item)
                                  : zy_list_get(data, i, &item);
        PyObject *k = key ? to_host(*(const ZyValue *)key, depth + 1, budget) : NULL;
        PyObject *x = status == ZY_COLL_OK ? to_host(*(const ZyValue *)item, depth + 1, budget) : NULL;
        int rc = !x || (map && !k) ? -1 :
            (map ? PyDict_SetItem(result, k, x) : PyList_Append(result, x));
        Py_XDECREF(k);
        Py_XDECREF(x);
        if (rc) {
            Py_DECREF(result);
            return NULL;
        }
    }
    return result;
}

static bool from_host(ZyHeap *heap, PyObject *x, ZyValue *out, unsigned depth)
{
    if (depth > 32) return false;
    if (x == Py_None) *out = zy_nil();
    else if (PyBool_Check(x)) *out = zy_logic(x == Py_True);
    else if (PyLong_Check(x)) *out = zy_whole(PyLong_AsLongLong(x));
    else if (PyFloat_Check(x)) *out = zy_real(PyFloat_AsDouble(x));
    else if (PyUnicode_Check(x)) {
        Py_ssize_t n;
        const char *s = PyUnicode_AsUTF8AndSize(x, &n);
        return s && zy_text_new(heap, s, (size_t)n, out) == ZY_VAL_OK;
    } else {
        bool map = PyDict_Check(x);
        if (!map && !PyList_Check(x) && !PyTuple_Check(x)) return false;
        ZyGcObject *holder;
        if (map) {
            ZyMap *table;
            if (zy_map_new(zy_value_item_type(), sizeof(ZyValue), &table) != ZY_COLL_OK)
                return false;
            holder = zy_gc_adopt_map(heap, table, zy_gc_trace_value, zy_gc_trace_value);
            if (!holder) zy_map_free(table);
        } else holder = zy_gc_value_list_new(heap);
        if (!holder || !zy_gc_add_root(heap, &holder)) return false;
        void *data = zy_gc_collection_data(holder);
        ZyValue k = zy_nil(), item;
        bool ok = zy_gc_add_source(heap, &k, zy_gc_trace_value);
        Py_ssize_t pos = 0, n = PyObject_Length(x);
        for (Py_ssize_t i = 0; ok && i < n; i++) {
            PyObject *key, *value;
            if (map) {
                ok = PyDict_Next(x, &pos, &key, &value) &&
                     from_host(heap, key, &k, depth + 1) &&
                     from_host(heap, value, &item, depth + 1) &&
                     zy_map_set(data, &k, &item) == ZY_COLL_OK;
            } else {
                value = PySequence_Fast_GET_ITEM(x, i);
                ok = from_host(heap, value, &item, depth + 1) &&
                     zy_list_append(data, &item) == ZY_COLL_OK;
            }
        }
        zy_gc_remove_root(heap, &k);
        zy_gc_remove_root(heap, &holder);
        if (!ok) return false;
        *out = zy_from_object(holder);
    }
    return !PyErr_Occurred();
}

bool zy_host_call(VM *vm, const ZyValue *args, ZyValue *out)
{
    if (!init_host()) {
        if (Py_IsInitialized()) PyErr_Print();
        return zy_vm_error(vm, ZY_ERROR_RUNTIME, "cannot initialize standard library");
    }
    size_t budget = 1000000;
    PyObject *name = to_host(args[0], 0, &budget);
    PyObject *fn = name && PyUnicode_Check(name) ? PyDict_GetItem(dispatch, name) : NULL;
    PyObject *params = fn ? to_host(args[1], 0, &budget) : NULL;
    PyObject *tuple = params && PyList_Check(params) ? PyList_AsTuple(params) : NULL;
    PyObject *result = tuple ? PyObject_CallObject(fn, tuple) : NULL;
    bool ok = result && from_host(vm->state.heap, result, out, 0);
    Py_XDECREF(result);
    Py_XDECREF(tuple);
    Py_XDECREF(params);
    Py_XDECREF(name);
    if (ok) return true;
    PyObject *kind = NULL, *error = NULL, *trace = NULL;
    PyErr_Fetch(&kind, &error, &trace);
    PyObject *message = error ? PyObject_Str(error) : NULL;
    const char *text = message ? PyUnicode_AsUTF8(message) : NULL;
    zy_vm_error(vm, ZY_ERROR_RUNTIME, "stdlib: %.160s", text ? text : "unsupported operation or value");
    Py_XDECREF(message);
    Py_XDECREF(kind);
    Py_XDECREF(error);
    Py_XDECREF(trace);
    PyErr_Clear();
    return false;
}
