#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#define _POSIX_C_SOURCE 200809L
#include "native.h"
#include <glib/gstdio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <stdlib.h>
#else
#include <sys/random.h>
#endif
#include <time.h>

static J *take(char *p)
{
    J *v = p ? json_string(p) : NULL;
    g_free(p);
    return v;
}

static J *files(const char *name, J *args)
{
    const char *path = STR(0);
    if (IS("fs.exists")) return json_boolean(g_file_test(path, G_FILE_TEST_EXISTS));
    if (IS("fs.read")) {
        g_autofree char *buf = NULL;
        gsize n;
        return g_file_get_contents(path, &buf, &n, NULL) ? json_stringn(buf, n) : NULL;
    }
    if (IS("fs.write"))
        return g_file_set_contents(path, STR(1), -1, NULL) ?
            json_integer(g_utf8_strlen(STR(1), -1)) : NULL;
    if (IS("path.join")) return g_path_is_absolute(STR(1)) ? json_string(STR(1)) :
        take(g_build_filename(path, STR(1), NULL));
    if (IS("path.dirname")) return strpbrk(path, "/\\") ? take(g_path_get_dirname(path)) : json_string("");
    if (IS("path.basename")) return take(g_path_get_basename(path));
    if (IS("path.absolute")) return take(g_canonicalize_filename(path, NULL));
    if (IS("zypm.install")) {
        g_autofree char *base = g_path_get_basename(path);
        if (!g_regex_match_simple("^[A-Za-z_][A-Za-z_0-9]*\\.zy\\z", base, 0, 0) ||
            g_mkdir_with_parents(STR(1), 0755)) return NULL;
        g_autofree char *dest = g_build_filename(STR(1), base, NULL);
        g_autofree char *buf = NULL;
        gsize n;
        if (!g_file_get_contents(path, &buf, &n, NULL) ||
            n > G_MAXSSIZE || !g_utf8_validate(buf, (gssize)n, NULL)) return NULL;
        FILE *file = g_fopen(dest, "wbx");
        if (!file) return NULL;
        size_t wrote = fwrite(buf, 1, n, file);
        if (fclose(file) || wrote != n) {
            g_remove(dest);
            return NULL;
        }
        return json_stringn(base, strlen(base)-3);
    }
    g_autoptr(GDir) dir = g_dir_open(path, 0, NULL);
    if (!dir) return NULL;
    g_autoptr(GList) names = NULL;
    const char *entry;
    while ((entry = g_dir_read_name(dir))) {
        if (IS("zypm.modules")) {
            if (!g_str_has_suffix(entry, ".zy")) continue;
            g_autofree char *file = g_build_filename(path, entry, NULL);
            if (!g_file_test(file, G_FILE_TEST_IS_REGULAR)) continue;
        }
        names = g_list_prepend(names, g_strdup(entry));
    }
    names = g_list_sort(names, (GCompareFunc)g_strcmp0);
    J *rows = json_array();
    for (GList *p = names; p; p = p->next) {
        char *s = p->data;
        json_array_append_new(rows, json_stringn(s, strlen(s)-(IS("zypm.modules") ? 3u : 0u)));
        g_free(s);
    }
    return rows;
}

static J *strings(const char *name, J *args)
{
    const char *s = STR(0);
    if (IS("string.upper")) return take(g_utf8_strup(s, -1));
    if (IS("string.lower")) return take(g_utf8_strdown(s, -1));
    if (IS("string.strip")) {
        g_autofree char *buf = g_strdup(s);
        return json_string(g_strstrip(buf));
    }
    if (IS("string.join")) {
        GString *out = g_string_new(NULL);
        for (size_t i = 0; i < json_array_size(ARG(1)); i++) {
            const char *part = json_string_value(json_array_get(ARG(1), i));
            if (!part) {
                g_string_free(out, TRUE);
                return NULL;
            }
            if (i) g_string_append(out, s);
            g_string_append(out, part);
        }
        return take(g_string_free(out, FALSE));
    }
    if (IS("string.replace") || IS("string.split")) {
        if (!*STR(1)) return NULL;
        if (!*s && IS("string.split")) return json_pack("[s]", "");
        g_auto(GStrv) parts = g_strsplit(s, STR(1), -1);
        if (IS("string.replace")) return take(g_strjoinv(STR(2), parts));
        J *out = json_array();
        for (size_t i = 0; parts[i]; i++) json_array_append_new(out, json_string(parts[i]));
        return out;
    }
    g_autofree char *pattern = IS("regex.matches") ? g_strdup_printf("\\A(?:%s)\\z", s) : g_strdup(s);
    g_autoptr(GRegex) re = g_regex_new(pattern, 0, 0, NULL);
    if (!re) return NULL;
    if (IS("regex.replace")) return take(g_regex_replace(re, STR(2), -1, 0, STR(1), 0, NULL));
    if (IS("regex.matches")) return json_boolean(g_regex_match(re, STR(1), 0, NULL));
    g_autoptr(GMatchInfo) info = NULL;
    g_regex_match(re, STR(1), 0, &info);
    J *matches = json_array();
    int groups = g_regex_get_capture_count(re);
    while (g_match_info_matches(info)) {
        if (groups < 2) json_array_append_new(matches, take(g_match_info_fetch(info, groups)));
        else {
            J *parts = json_array();
            for (int i = 1; i <= groups; i++) json_array_append_new(parts, take(g_match_info_fetch(info, i)));
            json_array_append_new(matches, parts);
        }
        if (!g_match_info_next(info, NULL)) break;
    }
    return matches;
}

static J *token(json_int_t n)
{
    if (n < 0 || n > 65536) return NULL;
    GString *out = g_string_new(NULL);
    while (n > 0) {
        unsigned char bytes[256];
        gssize got = (gssize)MIN(n, 256);
#ifdef _WIN32
        if (BCryptGenRandom(NULL, bytes, (ULONG)got, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) got = -1;
#elif defined(__APPLE__)
        arc4random_buf(bytes, (size_t)got);
#else
        got = getrandom(bytes, (size_t)got, 0);
#endif
        if (got <= 0) {
            g_string_free(out, TRUE);
            return NULL;
        }
        for (gssize i = 0; i < got; i++) g_string_append_printf(out, "%02x", bytes[i]);
        n -= got;
    }
    return take(g_string_free(out, FALSE));
}

J *zy_core(const char *name, J *args)
{
    if (IS("math.pi")) return json_real(G_PI);
    if (IS("math.sqrt")) return json_real(sqrt(NUM(0)));
    if (IS("math.sin")) return json_real(sin(NUM(0)));
    if (IS("math.cos")) return json_real(cos(NUM(0)));
    if (IS("math.pow")) return json_real(pow(NUM(0), NUM(1)));
    if (IS("math.floor") || IS("math.ceil")) {
        if (json_is_integer(ARG(0))) return json_incref(ARG(0));
        double n = IS("math.floor") ? floor(NUM(0)) : ceil(NUM(0));
        return n < -0x1p63 || n >= 0x1p63 ? NULL : json_integer((json_int_t)n);
    }
    if (IS("random.unit")) return json_real(g_random_double());
    if (IS("random.integer")) {
        if (INT(0) > INT(1)) return NULL;
        guint64 width = (guint64)INT(1) - (guint64)INT(0) + 1, x;
        do {
            x = ((guint64)g_random_int() << 32) | g_random_int();
        } while (width && x < (0-width) % width);
        return json_integer((json_int_t)((guint64)INT(0) + (width ? x % width : x)));
    }
    if (IS("random.choice")) {
        size_t n = json_array_size(ARG(0));
        if (!n) return NULL;
        size_t index = (size_t)g_random_int_range(0, (gint)n);
        return json_incref(json_array_get(ARG(0), index));
    }
    if (IS("time.now")) return json_real((double)g_get_real_time()/1e6);
    if (IS("time.monotonic")) return json_real((double)g_get_monotonic_time()/1e6);
    if (IS("time.sleep")) {
        if (INT(0) < 0 || INT(0) > G_MAXINT32) return NULL;
        g_usleep((gulong)INT(0) * 1000);
        return json_null();
    }
    if (IS("datetime.now")) {
        g_autoptr(GDateTime) now = g_date_time_new_now_utc();
        return take(g_date_time_format_iso8601(now));
    }
    if (IS("datetime.format")) {
        if (NUM(0) < -62135596800.0 || NUM(0) >= 253402300800.0) return NULL;
        g_autoptr(GDateTime) dt = g_date_time_new_from_unix_utc((gint64)floor(NUM(0)));
        return dt ? take(g_date_time_format(dt, STR(1))) : NULL;
    }
    if (IS("os.cwd")) return take(g_get_current_dir());
    if (IS("os.platform")) {
#ifdef _WIN32
        return json_string("win32");
#elif defined(__APPLE__)
        return json_string("darwin");
#elif defined(__linux__)
        return json_string("linux");
#else
        return json_string("unix");
#endif
    }
    if (IS("env.get")) {
        const char *v = g_getenv(STR(0));
        return v ? json_string(v) : json_null();
    }
    if (IS("uuid.v4")) return take(g_uuid_string_random());
    if (IS("crypto.token")) return token(INT(0));
    if (IS("crypto.sha256")) return take(g_compute_checksum_for_string(G_CHECKSUM_SHA256, STR(0), -1));
    if (IS("crypto.hmac")) return take(g_compute_hmac_for_string(G_CHECKSUM_SHA256,
        (const guchar *)STR(0), strlen(STR(0)), STR(1), -1));
    if (IS("logging.info") || IS("logging.warning")) {
        fprintf(stderr, "%s %s\n", name, STR(0));
        return json_null();
    }
    if (IS("testing.equal")) return json_equal(ARG(0), ARG(1)) ? json_true() : NULL;
    if (IS("collections.unique")) {
        json_auto_t *seen = json_object();
        J *out = json_array();
        for (size_t i = 0; i < json_array_size(ARG(0)); i++) {
            J *x = json_array_get(ARG(0), i);
            g_autofree char *key = json_dumps(x, JSON_ENCODE_ANY | JSON_SORT_KEYS);
            if (key && !json_object_get(seen, key)) {
                json_object_set(seen, key, json_true());
                json_array_append(out, x);
            }
        }
        return out;
    }
    if (g_str_has_prefix(name, "string.") || g_str_has_prefix(name, "regex.")) return strings(name, args);
    return files(name, args);
}
