#include "native.h"
#include <libsoup/soup.h>

static J *read_utf8(GInputStream *stream)
{
    g_autoptr(GByteArray) bytes = g_byte_array_new();
    unsigned char buffer[8192];
    for (;;) {
        gssize n = g_input_stream_read(stream, buffer, sizeof buffer, NULL, NULL);
        if (n < 0 || bytes->len + (guint)n > LIMIT) return NULL;
        if (!n) break;
        g_byte_array_append(bytes, buffer, (guint)n);
    }
    return bytes->len ? json_stringn((const char *)bytes->data, bytes->len) : json_string("");
}

static J *request(const char *url, J *payload)
{
    if (!g_str_has_prefix(url, "https://") && !g_str_has_prefix(url, "http://")) return NULL;
    g_autoptr(SoupSession) session = soup_session_new_with_options("timeout", 10u, NULL);
    g_autoptr(SoupMessage) message = soup_message_new(payload ? "POST" : "GET", url);
    if (!message) return NULL;
    if (payload) {
        g_autofree char *data = json_dumps(payload, JSON_ENCODE_ANY);
        if (!data) return NULL;
        g_autoptr(GBytes) bytes = g_bytes_new(data, strlen(data));
        soup_message_set_request_body_from_bytes(message, "application/json", bytes);
    }
    g_autoptr(GInputStream) stream = soup_session_send(session, message, NULL, NULL);
    if (!stream || !SOUP_STATUS_IS_SUCCESSFUL(soup_message_get_status(message))) return NULL;
    return read_utf8(stream);
}

typedef struct {
    GMainLoop *loop;
    J *routes;
    json_int_t remaining;
} Server;

static void handle(SoupServer *server, SoupServerMessage *message, const char *path,
                   GHashTable *query, gpointer user)
{
    (void)server;
    (void)query;
    Server *state = user;
    J *route = json_object_get(state->routes, path);
    const char *method = soup_server_message_get_method(message);
    unsigned code = route ? SOUP_STATUS_OK : SOUP_STATUS_NOT_FOUND;
    json_auto_t *answer = json_incref(route ? route : json_null());
    if (route && !strcmp(method, "POST")) {
        SoupMessageBody *body = soup_server_message_get_request_body(message);
        json_auto_t *data = body->length > 0 && body->length <= LIMIT ?
            json_loadb(body->data, (size_t)body->length, JSON_DECODE_ANY, NULL) : NULL;
        if (!data) code = SOUP_STATUS_BAD_REQUEST;
        else {
            json_decref(answer);
            answer = json_pack("{s:O,s:O}", "data", data, "result", route);
        }
    } else if (strcmp(method, "GET")) code = SOUP_STATUS_METHOD_NOT_ALLOWED;
    g_autofree char *text = json_dumps(answer, JSON_ENCODE_ANY);
    soup_server_message_set_status(message, code, NULL);
    if (text) soup_server_message_set_response(message, "application/json", SOUP_MEMORY_COPY,
                                                text, strlen(text));
    --state->remaining;
}

static void sent(SoupServer *server, SoupServerMessage *message, gpointer user)
{
    (void)server;
    (void)message;
    Server *state = user;
    if (state->remaining <= 0) g_main_loop_quit(state->loop);
}

static gboolean expire(gpointer user)
{
    g_main_loop_quit(user);
    return G_SOURCE_CONTINUE;
}

static J *serve(J *args)
{
    if (INT(1) < 1 || INT(1) > 65535 || INT(2) < 1) return NULL;
    g_autoptr(SoupServer) server = soup_server_new(NULL, NULL);
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    Server state = {loop, ARG(0), INT(2)};
    soup_server_add_handler(server, NULL, handle, &state, NULL);
    g_signal_connect(server, "request-finished", G_CALLBACK(sent), &state);
    if (!soup_server_listen_local(server, (guint)INT(1), SOUP_SERVER_LISTEN_IPV4_ONLY, NULL)) return NULL;
    guint timer = g_timeout_add_seconds(10, expire, loop);
    g_main_loop_run(loop);
    g_source_remove(timer);
    soup_server_disconnect(server);
    return state.remaining <= 0 ? json_null() : NULL;
}

J *zy_network(const char *name, J *args)
{
    if (IS("http.get")) return request(STR(0), NULL);
    if (IS("http.post")) return request(STR(0), ARG(1));
    if (IS("zyweb.serve")) return serve(args);
    if (IS("socket.resolve")) {
        g_autoptr(GResolver) resolver = g_resolver_get_default();
        GList *addresses = g_resolver_lookup_by_name(resolver, STR(0), NULL, NULL);
        if (!addresses) return NULL;
        g_autofree char *ip = g_inet_address_to_string(addresses->data);
        g_resolver_free_addresses(addresses);
        return json_string(ip);
    }
    if (IS("socket.exchange")) {
        if (INT(1) < 1 || INT(1) > 65535) return NULL;
        g_autoptr(GSocketClient) client = g_socket_client_new();
        g_socket_client_set_timeout(client, 5);
        g_socket_client_set_enable_proxy(client, FALSE);
        g_autoptr(GSocketConnection) connection =
            g_socket_client_connect_to_host(client, STR(0), (guint16)INT(1), NULL, NULL);
        if (!connection) return NULL;
        GIOStream *stream = G_IO_STREAM(connection);
        if (!g_output_stream_write_all(g_io_stream_get_output_stream(stream), STR(2),
            strlen(STR(2)), NULL, NULL, NULL) ||
            !g_socket_shutdown(g_socket_connection_get_socket(connection), FALSE, TRUE, NULL))
            return NULL;
        return read_utf8(g_io_stream_get_input_stream(stream));
    }
    if (IS("zybot.message")) {
        J *text = json_object_get(json_object_get(ARG(0), "message"), "text");
        return text ? json_incref(text) : json_null();
    }
    if (!g_regex_match_simple("^[0-9]+:[a-zA-Z0-9_-]+\\z", STR(0), 0, 0)) return NULL;
    g_autofree char *url = g_strdup_printf("https://api.telegram.org/bot%s/%s",
        STR(0), IS("zybot.me") ? "getMe" : "sendMessage");
    json_auto_t *body = IS("zybot.me") ? json_object() :
        json_pack("{s:O,s:O}", "chat_id", ARG(1), "text", ARG(2));
    json_auto_t *reply = request(url, body);
    return reply ? json_loads(json_string_value(reply), 0, NULL) : NULL;
}
