#include "vm_internal.h"
#include "collection_roots.h"
#include "zyron/collection.h"
#include "zyron/conversion.h"
#include "native.h"

static J *encode(ZyValue value, unsigned depth, size_t *budget)
{
    if (depth > 32 || !*budget) return NULL;
    --*budget;
    switch (value.tag) {
    case ZY_VALUE_NIL: return json_null();
    case ZY_VALUE_LOGIC: return json_boolean(value.as.logic);
    case ZY_VALUE_WHOLE: return json_integer(value.as.whole);
    case ZY_VALUE_REAL: return json_real(value.as.real);
    case ZY_VALUE_RUNE: {
        char buf[6];
        return json_stringn(buf, (size_t)g_unichar_to_utf8(value.as.rune, buf));
    }
    case ZY_VALUE_OCTET: return json_integer(value.as.octet);
    case ZY_VALUE_OBJECT: break;
    default: return NULL;
    }
    if (zy_is_text(value)) {
        const ZyText *s = zy_text_view(value);
        return json_stringn(s->bytes, s->length);
    }
    bool map = zy_object_kind(value) == ZY_OBJ_MAP;
    if (!map && zy_object_kind(value) != ZY_OBJ_LIST) return NULL;
    void *data = zy_gc_collection_data(value.as.object);
    size_t n = map ? zy_map_length(data) : zy_list_length(data);
    ZyCollCursor cursor = {0};
    json_auto_t *out = map ? json_object() : json_array();
    for (size_t i = 0; i < n; i++) {
        const void *key, *item;
        if (map) {
            if (zy_map_next(data, &cursor, &key, &item) != ZY_COLL_OK) return NULL;
            if (!zy_is_text(*(const ZyValue *)key)) return NULL;
            const ZyText *k = zy_text_view(*(const ZyValue *)key);
            if (memchr(k->bytes, 0, k->length)) return NULL;
            g_autofree char *field = g_strndup(k->bytes, k->length);
            if (json_object_set_new(out, field, encode(*(const ZyValue *)item, depth+1, budget)))
                return NULL;
        } else if (zy_list_get(data, i, &item) != ZY_COLL_OK ||
                   json_array_append_new(out, encode(*(const ZyValue *)item, depth+1, budget)))
            return NULL;
    }
    return json_incref(out);
}

static ZyGcObject *new_map(ZyHeap *heap)
{
    ZyMap *table;
    if (zy_map_new(zy_value_item_type(), sizeof(ZyValue), &table) != ZY_COLL_OK) return NULL;
    ZyGcObject *obj = zy_gc_adopt_map(heap, table, zy_gc_trace_value, zy_gc_trace_value);
    if (!obj) zy_map_free(table);
    return obj;
}

static bool decode(ZyHeap *heap, J *x, ZyValue *out, unsigned depth)
{
    if (!x || depth > 32) return false;
    if (json_is_null(x)) *out = zy_nil();
    else if (json_is_boolean(x)) *out = zy_logic(json_is_true(x));
    else if (json_is_integer(x)) *out = zy_whole(json_integer_value(x));
    else if (json_is_real(x)) *out = zy_real(json_real_value(x));
    else if (json_is_string(x))
        return zy_text_new(heap, json_string_value(x), json_string_length(x), out) == ZY_VAL_OK;
    else {
        bool map = json_is_object(x);
        ZyGcObject *holder = map ? new_map(heap) : zy_gc_value_list_new(heap);
        if (!holder || !zy_gc_add_root(heap, &holder)) return false;
        void *data = zy_gc_collection_data(holder);
        ZyValue k = zy_nil(), item;
        bool ok = zy_gc_add_source(heap, &k, zy_gc_trace_value);
        if (map) {
            const char *key;
            J *v;
            json_object_foreach(x, key, v) {
                ok = ok && zy_text_new(heap, key, strlen(key), &k) == ZY_VAL_OK &&
                    decode(heap, v, &item, depth+1) && zy_map_set(data, &k, &item) == ZY_COLL_OK;
                if (!ok) break;
            }
        } else {
            for (size_t i = 0; ok && i < json_array_size(x); i++)
                ok = decode(heap, json_array_get(x, i), &item, depth+1) &&
                     zy_list_append(data, &item) == ZY_COLL_OK;
        }
        zy_gc_remove_root(heap, &k);
        zy_gc_remove_root(heap, &holder);
        if (!ok) return false;
        *out = zy_from_object(holder);
    }
    return true;
}

/* Use VM keys directly so integer keys retain their type. */
static bool count_items(VM *vm, ZyValue params, ZyValue *out)
{
    if (params.tag != ZY_VALUE_OBJECT || zy_object_kind(params) != ZY_OBJ_LIST) return false;
    void *list = zy_gc_collection_data(params.as.object);
    const void *p;
    if (zy_list_length(list) != 1 || zy_list_get(list, 0, &p) != ZY_COLL_OK) return false;
    ZyValue input = *(const ZyValue *)p;
    if (input.tag != ZY_VALUE_OBJECT || zy_object_kind(input) != ZY_OBJ_LIST) return false;
    void *items = zy_gc_collection_data(input.as.object);
    ZyGcObject *obj = new_map(vm->state.heap);
    if (!obj) return false;
    void *table = zy_gc_collection_data(obj);
    for (size_t i = 0; i < zy_list_length(items); i++) {
        const void *old;
        if (zy_list_get(items, i, &p) != ZY_COLL_OK) return false;
        ZyValue n = zy_whole(1);
        if (zy_map_get(table, p, &old) == ZY_COLL_OK) n.as.whole += ((const ZyValue *)old)->as.whole;
        if (zy_map_set(table, p, &n) != ZY_COLL_OK) return false;
    }
    *out = zy_from_object(obj);
    return true;
}

static bool accepts(J *x, char type)
{
    switch (type) {
    case 's': return json_is_string(x) && strlen(json_string_value(x)) == json_string_length(x);
    case 'i': return json_is_integer(x);
    case 'n': return json_is_number(x);
    case 'a': return json_is_array(x);
    case 'o': return json_is_object(x);
    case '*': return true;
    default: return false;
    }
}

bool zy_native_call(VM *vm, const ZyValue *values, ZyValue *out)
{
    static const struct { const char *op, *types; J *(*call)(const char *, J *); } api[] = {
#include "api.def"
    };
    const ZyText *key = zy_is_text(values[0]) ? zy_text_view(values[0]) : NULL;
    if (!key) return zy_vm_error(vm, ZY_ERROR_TYPE, "expected library function name");
    const char *name = key->bytes;
    if (key->length == 17 && !memcmp(name, "collections.count", 17))
        return count_items(vm, values[1], out) || zy_vm_error(vm, ZY_ERROR_TYPE, "invalid count keys");
    for (size_t i = 0; i < G_N_ELEMENTS(api); i++) {
        if (key->length != strlen(api[i].op) || memcmp(name, api[i].op, key->length)) continue;
        size_t budget = 1000000;
        json_auto_t *args = encode(values[1], 0, &budget);
        const char *types = api[i].types;
        if (!json_is_array(args) || json_array_size(args) != strlen(types))
            return zy_vm_error(vm, ZY_ERROR_TYPE, "%s: invalid arguments", api[i].op);
        for (size_t j = 0; types[j]; j++)
            if (!accepts(ARG(j), types[j]))
                return zy_vm_error(vm, ZY_ERROR_TYPE, "%s: invalid argument %zu", api[i].op, j+1);
        json_auto_t *result = api[i].call(api[i].op, args);
        return decode(vm->state.heap, result, out, 0) ||
               zy_vm_error(vm, ZY_ERROR_RUNTIME, "%s failed", api[i].op);
    }
    return zy_vm_error(vm, ZY_ERROR_RUNTIME, "unknown library function");
}
