#include "native.h"
#include <sqlite3.h>
#include <stdlib.h>

static J *parse_csv(const char *s)
{
    json_auto_t *rows = json_array();
    while (*s) {
        J *row = json_array();
        json_array_append_new(rows, row);
        if (*s != '\r' && *s != '\n') {
            for (;;) {
                GString *field = g_string_new(NULL);
                if (*s == '"') {
                    s++;
                    while (*s) {
                        if (*s == '"') {
                            if (s[1] != '"') break;
                            s++;
                        }
                        g_string_append_c(field, *s++);
                    }
                    if (*s != '"') {
                        g_string_free(field, TRUE);
                        return NULL;
                    }
                    s++;
                } else {
                    while (*s && !strchr(",\r\n", *s)) g_string_append_c(field, *s++);
                }
                json_array_append_new(row, json_string(field->str));
                g_string_free(field, TRUE);
                if (*s != ',') break;
                s++;
            }
        }
        if (*s && *s != '\r' && *s != '\n') return NULL;
        if (*s == '\r') s++;
        if (*s == '\n') s++;
    }
    return json_incref(rows);
}

static J *write_csv(J *rows)
{
    GString *out = g_string_new(NULL);
    for (size_t i = 0; i < json_array_size(rows); i++) {
        J *row = json_array_get(rows, i);
        if (!json_is_array(row)) goto bad;
        for (size_t j = 0; j < json_array_size(row); j++) {
            if (j) g_string_append_c(out, ',');
            J *v = json_array_get(row, j);
            g_autofree char *render = json_is_string(v) ? NULL : json_dumps(v, JSON_ENCODE_ANY);
            const char *s = json_is_null(v) ? "" : (render ? render : json_string_value(v));
            if (!s) goto bad;
            bool quote = strpbrk(s, ",\r\n\"") || (!*s && json_array_size(row) == 1);
            if (quote) g_string_append_c(out, '"');
            for (; *s; s++) {
                if (*s == '"') g_string_append_c(out, '"');
                g_string_append_c(out, *s);
            }
            if (quote) g_string_append_c(out, '"');
        }
        g_string_append_c(out, '\n');
    }
    J *result = json_string(out->str);
    g_string_free(out, TRUE);
    return result;
bad:
    g_string_free(out, TRUE);
    return NULL;
}

static int bind_arg(sqlite3_stmt *stmt, int i, J *v)
{
    if (json_is_null(v)) return sqlite3_bind_null(stmt, i);
    if (json_is_boolean(v)) return sqlite3_bind_int(stmt, i, json_is_true(v));
    if (json_is_integer(v)) return sqlite3_bind_int64(stmt, i, json_integer_value(v));
    if (json_is_real(v)) return sqlite3_bind_double(stmt, i, json_real_value(v));
    if (json_is_string(v)) return sqlite3_bind_text64(stmt, i, json_string_value(v),
        json_string_length(v), SQLITE_TRANSIENT, SQLITE_UTF8);
    return SQLITE_MISMATCH;
}

static J *column(sqlite3_stmt *stmt, int i)
{
    switch (sqlite3_column_type(stmt, i)) {
    case SQLITE_NULL: return json_null();
    case SQLITE_INTEGER: return json_integer(sqlite3_column_int64(stmt, i));
    case SQLITE_FLOAT: return json_real(sqlite3_column_double(stmt, i));
    case SQLITE_TEXT: {
        const char *s = (const char *)sqlite3_column_text(stmt, i);
        return s ? json_stringn(s, (size_t)sqlite3_column_bytes(stmt, i)) : NULL;
    }
    default: return NULL;
    }
}

static J *query(sqlite3 *db, const char *sql, J *params)
{
    sqlite3_stmt *stmt = NULL;
    const char *tail;
    json_auto_t *rows = json_array();
    J *result = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, &tail) != SQLITE_OK || !stmt) goto done;
    while (g_ascii_isspace(*tail)) tail++;
    if (*tail || (size_t)sqlite3_bind_parameter_count(stmt) != json_array_size(params)) goto done;
    for (int i = 1; i <= sqlite3_bind_parameter_count(stmt); i++)
        if (bind_arg(stmt, i, json_array_get(params, (size_t)i-1)) != SQLITE_OK) goto done;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        J *row = json_array();
        json_array_append_new(rows, row);
        for (int i = 0; i < sqlite3_column_count(stmt); i++)
            if (json_array_append_new(row, column(stmt, i))) goto done;
    }
    if (rc == SQLITE_DONE)
        result = sqlite3_column_count(stmt) ? json_incref(rows) : json_integer(sqlite3_changes(db));
done:
    sqlite3_finalize(stmt);
    return result;
}

static J *database(sqlite3 *db, const char *name, J *args)
{
    if (IS("sqlite.execute")) return query(db, STR(1), ARG(2));
    if (!g_regex_match_simple("^[a-zA-Z_][a-zA-Z_0-9]*\\z", STR(1), 0, 0)) return NULL;
    if (IS("zyorm.save")) {
        g_autofree char *create = g_strdup_printf(
            "CREATE TABLE IF NOT EXISTS \"%s\"(id INTEGER PRIMARY KEY,data TEXT NOT NULL)", STR(1));
        if (sqlite3_exec(db, create, NULL, NULL, NULL) != SQLITE_OK) return NULL;
        g_autofree char *insert = g_strdup_printf("INSERT INTO \"%s\"(data) VALUES(?)", STR(1));
        g_autofree char *data = json_dumps(ARG(2), JSON_ENCODE_ANY);
        if (!data) return NULL;
        json_auto_t *params = json_pack("[s]", data);
        json_auto_t *status = query(db, insert, params);
        return status ? json_integer(sqlite3_last_insert_rowid(db)) : NULL;
    }
    g_autofree char *select = g_strdup_printf("SELECT data FROM \"%s\" WHERE id=?", STR(1));
    json_auto_t *params = json_pack("[O]", ARG(2));
    json_auto_t *rows = query(db, select, params);
    if (!rows) return NULL;
    if (!json_array_size(rows)) return json_null();
    const char *s = json_string_value(json_array_get(json_array_get(rows, 0), 0));
    return s ? json_loads(s, JSON_DECODE_ANY, NULL) : NULL;
}

J *zy_data(const char *name, J *args)
{
    if (IS("json.dumps")) {
        g_autofree char *buf = json_dumps(ARG(0), JSON_ENCODE_ANY | JSON_PRESERVE_ORDER);
        return buf ? json_string(buf) : NULL;
    }
    if (IS("json.loads")) return json_loads(STR(0), JSON_DECODE_ANY | JSON_ALLOW_NUL, NULL);
    if (IS("csv.loads")) return parse_csv(STR(0));
    if (IS("csv.dumps")) return write_csv(ARG(0));
    sqlite3 *db = NULL;
    J *result = NULL;
    if (sqlite3_open(STR(0), &db) == SQLITE_OK) result = database(db, name, args);
    sqlite3_close(db);
    return result;
}
