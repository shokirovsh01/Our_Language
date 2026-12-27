#ifndef ZY_NATIVE_H
#define ZY_NATIVE_H
#include <stdbool.h>
#include <glib.h>
#include <jansson.h>
#include <string.h>

/* Functions borrow args and return one owned reference. NULL signals failure.
 * json_null() represents a successful nil. */
typedef json_t J;
#define ARG(i) json_array_get(args, (i))
#define STR(i) json_string_value(ARG(i))
#define NUM(i) json_number_value(ARG(i))
#define INT(i) json_integer_value(ARG(i))
#define IS(s) (strcmp(name, (s)) == 0)
#define LIMIT (4u * 1024u * 1024u)
J *zy_core(const char *name, J *args);
J *zy_data(const char *name, J *args);
J *zy_network(const char *name, J *args);
J *zy_gui(const char *name, J *args);
#endif
