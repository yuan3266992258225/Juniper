#include "server.h"
#include "backend.h"
#include "embedded.h"
#include "ui.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAX_HEADER_BYTES (64u * 1024u)
#define MAX_BODY_BYTES (8u * 1024u * 1024u)

typedef struct {
    const char *status;
    const char *content_type;
    const char *lang_status;
    char *body;
    size_t body_len;
} HttpResponse;

static void response_set(HttpResponse *response, const char *status,
                         const char *content_type, const char *lang_status,
                         char *body, size_t body_len) {
    response->status = status;
    response->content_type = content_type;
    response->lang_status = lang_status;
    response->body = body;
    response->body_len = body_len;
}

static char *take_string(const char *text, size_t *length) {
    if (length) *length = strlen(text);
    return jstrdup(text);
}

static void response_static(HttpResponse *response, const char *status,
                            const char *content_type, const char *body) {
    size_t length = 0;
    char *copy = take_string(body, &length);
    response_set(response, status, content_type, NULL, copy, length);
}

static void response_free(HttpResponse *response) {
    free(response->body);
    memset(response, 0, sizeof *response);
}

static ssize_t find_bytes(const unsigned char *haystack, size_t hay_len,
                          const char *needle, size_t needle_len) {
    if (needle_len == 0 || hay_len < needle_len) return -1;
    for (size_t i = 0; i + needle_len <= hay_len; i++) {
        if (memcmp(haystack + i, needle, needle_len) == 0) return (ssize_t)i;
    }
    return -1;
}

static int send_all(int fd, const char *data, size_t len) {
    while (len > 0) {
        ssize_t sent = send(fd, data, len, 0);
        if (sent < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        if (sent == 0) return 0;
        data += sent;
        len -= (size_t)sent;
    }
    return 1;
}

static int respond(int fd, const HttpResponse *response) {
    StrBuf head;
    sb_init(&head);
    sb_appendf(&head,
               "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n",
               response->status, response->content_type, response->body_len);
    if (response->lang_status) {
        sb_appendf(&head, "X-Lang-Status: %s\r\n", response->lang_status);
    }
    sb_append(&head, "\r\n");
    int ok = send_all(fd, head.data, head.len);
    if (ok && response->body_len > 0) {
        ok = send_all(fd, response->body, response->body_len);
    }
    sb_free(&head);
    return ok;
}

static char *evaluate_json(int ok, const RunReport *report, unsigned long ms,
                           const JunErr *error, size_t *length) {
    StrBuf out;
    sb_init(&out);
    sb_appendf(&out, "{\"ok\":%s,\"output\":", ok ? "true" : "false");
    value_quote_json(&out, report->output ? report->output : "",
                     report->output_len);
    sb_append(&out, ",\"value\":");
    if (report->last) value_write_compact(report->last, &out);
    else sb_append(&out, "null");
    sb_appendf(&out, ",\"statements\":%zu,\"ms\":%lu,\"error\":",
               report->statements, ms);
    if (error && error->message) {
        sb_appendf(&out, "{\"line\":%u,\"message\":", error->line);
        value_quote_json(&out, error->message, strlen(error->message));
        sb_append_char(&out, '}');
    } else {
        sb_append(&out, "null");
    }
    sb_append_char(&out, '}');
    return sb_detach(&out, length);
}

static HttpResponse route(const char *method, const char *path,
                          const unsigned char *body, size_t body_len) {
    HttpResponse response;
    memset(&response, 0, sizeof response);
    if (strcmp(method, "GET") == 0 && strcmp(path, "/") == 0) {
        response_static(
            &response, "200 OK", "text/plain; charset=utf-8",
            "Graphical browser: open 前端语言/浏览器/JuniperGrove.app or run the browser command.\n"
            "Juniper Grove is a self-drawn native desktop application.\n"
            "Machine-readable routes live under /api/*.\n");
        return response;
    }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/health") == 0) {
        response_static(&response, "200 OK", "text/plain; charset=utf-8",
                        "ok");
        return response;
    }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/ui") == 0) {
        char *summary = ui_summary();
        size_t length = strlen(summary);
        response_set(&response, "200 OK", "text/plain; charset=utf-8", NULL,
                     summary, length);
        return response;
    }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/api/examples") == 0) {
        StrBuf out;
        sb_init(&out);
        sb_append_char(&out, '[');
        for (size_t i = 0; i < EMBEDDED_EXAMPLE_COUNT; i++) {
            if (i) sb_append_char(&out, ',');
            sb_append(&out, "{\"name\":");
            value_quote_json(&out, EMBEDDED_EXAMPLES[i].name,
                             strlen(EMBEDDED_EXAMPLES[i].name));
            sb_append(&out, ",\"source\":");
            value_quote_json(&out, EMBEDDED_EXAMPLES[i].source,
                             strlen(EMBEDDED_EXAMPLES[i].source));
            sb_append_char(&out, '}');
        }
        sb_append_char(&out, ']');
        size_t length = 0;
        char *data = sb_detach(&out, &length);
        response_set(&response, "200 OK",
                     "application/json; charset=utf-8", NULL, data, length);
        return response;
    }
    int is_run = strcmp(method, "POST") == 0 &&
                 strcmp(path, "/api/run") == 0;
    int is_evaluate = strcmp(method, "POST") == 0 &&
                      strcmp(path, "/api/evaluate") == 0;
    if (is_run || is_evaluate) {
        if (!utf8_valid((const char *)body, body_len)) {
            response_static(&response, "400 Bad Request",
                            "text/plain; charset=utf-8",
                            "request body is not valid UTF-8\n");
            return response;
        }
        if (is_run) {
            RunReport report;
            JunErr err = {0, NULL};
            int ok = juniper_run_source((const char *)body, body_len, &report,
                                        &err);
            if (ok) {
                response_set(&response, "200 OK",
                             "text/plain; charset=utf-8", "ok",
                             report.output,
                             report.output_len);
                report.output = NULL;
                run_report_free(&report);
                return response;
            }
            StrBuf output;
            sb_init(&output);
            sb_appendf(&output, "Juniper error [line %u]: %s\n", err.line,
                       err.message ? err.message : "unknown error");
            size_t length = 0;
            char *data = sb_detach(&output, &length);
            jerr_clear(&err);
            run_report_free(&report);
            response_set(&response, "200 OK", "text/plain; charset=utf-8",
                         "error", data, length);
            return response;
        }
        struct timespec start, end;
        clock_gettime(CLOCK_MONOTONIC, &start);
        RunReport report;
        JunErr err = {0, NULL};
        int ok = juniper_run_source((const char *)body, body_len, &report,
                                    &err);
        clock_gettime(CLOCK_MONOTONIC, &end);
        unsigned long elapsed =
            (unsigned long)((end.tv_sec - start.tv_sec) * 1000 +
                            (end.tv_nsec - start.tv_nsec) / 1000000);
        size_t length = 0;
        char *json = evaluate_json(ok, &report, elapsed, ok ? NULL : &err,
                                   &length);
        if (!ok) jerr_clear(&err);
        run_report_free(&report);
        response_set(&response, "200 OK", "application/json; charset=utf-8",
                     NULL, json, length);
        return response;
    }
    response_static(&response, "404 Not Found", "text/plain; charset=utf-8",
                    "not found\n");
    return response;
}

static void *handle_connection(void *argument) {
    int fd = (int)(intptr_t)argument;
    struct timeval timeout = {5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);

    unsigned char *buffer = NULL;
    size_t length = 0, cap = 0;
    ssize_t header_end = -1;
    for (;;) {
        if (length == cap) {
            size_t next = cap ? cap * 2 : 8192;
            buffer = jrealloc(buffer, next);
            cap = next;
        }
        ssize_t got = recv(fd, buffer + length, cap - length, 0);
        if (got <= 0) break;
        length += (size_t)got;
        header_end = find_bytes(buffer, length, "\r\n\r\n", 4);
        if (header_end >= 0) break;
        if (length > MAX_HEADER_BYTES) break;
    }
    HttpResponse bad;
    memset(&bad, 0, sizeof bad);
    if (header_end < 0) {
        response_static(&bad, "400 Bad Request", "text/plain; charset=utf-8",
                        "bad request\n");
        respond(fd, &bad);
        response_free(&bad);
        free(buffer);
        close(fd);
        return NULL;
    }

    char *head = jstrndup((const char *)buffer, (size_t)header_end);
    char *save_line = NULL;
    char *request_line = strtok_r(head, "\r\n", &save_line);
    char *save_parts = NULL;
    char *method = request_line ? strtok_r(request_line, " \t", &save_parts) : NULL;
    char *target = method ? strtok_r(NULL, " \t", &save_parts) : NULL;
    char *version = target ? strtok_r(NULL, " \t", &save_parts) : NULL;
    if (!method || !target || !version) {
        response_static(&bad, "400 Bad Request", "text/plain; charset=utf-8",
                        "bad request\n");
        respond(fd, &bad);
        response_free(&bad);
        free(head);
        free(buffer);
        close(fd);
        return NULL;
    }
    char *method_copy = jstrdup(method);
    char *path = jstrdup(target);
    char *query = strchr(path, '?');
    if (query) *query = '\0';

    size_t wanted = 0;
    int has_length = 0;
    int expect_continue = 0;
    char *line;
    while ((line = strtok_r(NULL, "\r\n", &save_line)) != NULL) {
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = '\0';
        char *name = line;
        char *value = colon + 1;
        while (*value == ' ' || *value == '\t') value++;
        if (strcasecmp(name, "content-length") == 0) {
            char *end = NULL;
            errno = 0;
            unsigned long long parsed = strtoull(value, &end, 10);
            if (!errno && end && *end == '\0' && value[0] != '-') {
                wanted = (size_t)parsed;
                has_length = 1;
            }
        } else if (strcasecmp(name, "expect") == 0) {
            for (const char *p = value; *p; p++) {
                if (strncasecmp(p, "100-continue", 12) == 0) {
                    expect_continue = 1;
                    break;
                }
            }
        }
    }
    (void)has_length;
    if (wanted > MAX_BODY_BYTES) {
        response_static(&bad, "413 Payload Too Large",
                        "text/plain; charset=utf-8", "payload too large\n");
        respond(fd, &bad);
        response_free(&bad);
        free(method_copy);
        free(path);
        free(head);
        free(buffer);
        close(fd);
        return NULL;
    }
    size_t buffered = length - (size_t)header_end - 4;
    if (buffered > wanted) buffered = wanted;
    unsigned char *body = wanted ? jalloc(wanted) : NULL;
    if (buffered) memcpy(body, buffer + header_end + 4, buffered);
    if (expect_continue && buffered < wanted) {
        const char *cont = "HTTP/1.1 100 Continue\r\n\r\n";
        send_all(fd, cont, strlen(cont));
    }
    while (buffered < wanted) {
        ssize_t got = recv(fd, body + buffered, wanted - buffered, 0);
        if (got <= 0) break;
        buffered += (size_t)got;
    }
    if (buffered < wanted) {
        response_static(&bad, "400 Bad Request", "text/plain; charset=utf-8",
                        "incomplete request body\n");
        respond(fd, &bad);
        response_free(&bad);
        free(body);
        free(method_copy);
        free(path);
        free(head);
        free(buffer);
        close(fd);
        return NULL;
    }
    HttpResponse response = route(method_copy, path, body ? body : (const unsigned char *)"",
                                  wanted);
    respond(fd, &response);
    response_free(&response);
    free(body);
    free(method_copy);
    free(path);
    free(head);
    free(buffer);
    close(fd);
    return NULL;
}

int server_serve(unsigned port) {
    signal(SIGPIPE, SIG_IGN);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) {
        fprintf(stderr, "Juniper error [line 1]: cannot bind 127.0.0.1:%u: %s\n",
                port, strerror(errno));
        return 1;
    }
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
    struct sockaddr_in address;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons((uint16_t)port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, (struct sockaddr *)&address, sizeof address) != 0 ||
        listen(listener, 64) != 0) {
        fprintf(stderr, "Juniper error [line 1]: cannot bind 127.0.0.1:%u: %s\n",
                port, strerror(errno));
        close(listener);
        return 1;
    }
    printf("Juniper API listening on http://127.0.0.1:%u\n", port);
    fflush(stdout);
    for (;;) {
        int client = accept(listener, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR) continue;
            continue;
        }
        pthread_t thread;
        if (pthread_create(&thread, NULL, handle_connection,
                           (void *)(intptr_t)client) == 0) {
            pthread_detach(thread);
        } else {
            close(client);
        }
    }
    close(listener);
    return 0;
}
