#include "backend.h"
#include "browser.h"
#include "common.h"
#include "oksa.h"
#include "server.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#define DEFAULT_PORT 8131u

static const char *USAGE =
    "Juniper — general-purpose language with native JSON transformation (.jnp)\n"
    "\n"
    "usage:\n"
    "  juniper                         open the self-drawn graphical browser\n"
    "  juniper browser                 same as bare `juniper` (explicit)\n"
    "           [--frontend FILE.oksa] [--width N] [--height N]\n"
    "           [--example N] [--keys TEXT]\n"
    "  juniper render --out frame.ppm  paint one graphical frame into a binary PPM file\n"
    "           [--frontend FILE.oksa] [--width N] [--height N]\n"
    "           [--example N] [--keys TEXT]\n"
    "  juniper oksa check [file.oksa]  validate the independent graphical front-end language\n"
    "                                  (no file: check the embedded interface)\n"
    "  juniper run <file.jnp>          evaluate a program file\n"
    "  juniper eval '<source>'         evaluate source text\n"
    "  juniper serve [--port N]        serve the /api/* HTTP routes (default 8131)\n"
    "  juniper --help                  show this help\n"
    "\n"
    "graphical browser commands (Finnish):\n"
    "  suorita      run the current source\n"
    "  esimerkki N  load example N\n"
    "  tyhjennä     clear source and output\n"
    "  apua         help overlay, Esc closes it\n"
    "  muokkaa      multi-line editor, Esc saves and runs\n"
    "  lopeta       close the window (Ctrl-Q also quits)\n"
    "\n"
    "examples:\n"
    "  juniper\n"
    "  juniper oksa check 前端语言/示例/kokeilu.oksa\n"
    "  juniper render --out frame.ppm --frontend 前端语言/示例/kokeilu.oksa --width 1180 --height 760\n"
    "  juniper render --out frame.ppm --keys 'esimerkki 3\\nsuorita\\n'\n"
    "  juniper run 后端语言/示例/suodatus_projektio.jnp\n"
    "  juniper eval 'näytä { \"ok\": tosi, \"n\": 6 * 7 }'\n";

static int fail(const char *message) {
    fprintf(stderr, "Juniper error [line 1]: %s\n", message);
    return 1;
}

static int execute_source(const char *source, size_t len) {
    RunReport report;
    JunErr err = {0, NULL};
    if (!juniper_run_source(source, len, &report, &err)) {
        fprintf(stderr, "Juniper error [line %u]: %s\n", err.line,
                err.message ? err.message : "unknown error");
        jerr_clear(&err);
        run_report_free(&report);
        return 1;
    }
    if (report.output && report.output_len > 0)
        fwrite(report.output, 1, report.output_len, stdout);
    run_report_free(&report);
    return 0;
}

static int run_file(const char *path) {
    size_t len = 0;
    char *error = NULL;
    char *source = jread_file_text(path, &len, &error);
    if (!source) {
        StrBuf message;
        sb_init(&message);
        sb_appendf(&message, "cannot read `%s`: %s", path,
                   error ? error : "unknown error");
        int status = fail(message.data);
        sb_free(&message);
        free(error);
        return status;
    }
    int status = execute_source(source, len);
    free(source);
    return status;
}

static int parse_u16(const char *text, unsigned *out) {
    if (!text || !*text) return 0;
    errno = 0;
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 10);
    if (errno || !end || *end != '\0' || value > 65535 || text[0] == '-')
        return 0;
    *out = (unsigned)value;
    return 1;
}

static void chdir_for_app_bundle(void) {
#ifdef __APPLE__
    char executable[PATH_MAX];
    uint32_t size = sizeof executable;
    if (_NSGetExecutablePath(executable, &size) != 0) return;
    char *marker = strstr(executable, "/Contents/MacOS/");
    if (!marker) return;
    *marker = '\0';
    StrBuf macos;
    sb_init(&macos);
    sb_append(&macos, executable);
    sb_append(&macos, "/Contents/MacOS");
    if (chdir(macos.data) != 0) {
        /* Keeping the launch directory is a valid fallback. */
    }
    sb_free(&macos);
#endif
}

int main(int argc, char **argv) {
    if (argc <= 1) {
        chdir_for_app_bundle();
        return browser_command(0, NULL);
    }
    const char *command = argv[1];
    if (strcmp(command, "--help") == 0 || strcmp(command, "-h") == 0) {
        fputs(USAGE, stdout);
        return 0;
    }
    if (strcmp(command, "browser") == 0 || strcmp(command, "render") == 0 ||
        strcmp(command, "ui") == 0) {
        /*
         * The app bundle carries its examples and frontends under
         * Contents/MacOS.  Resolve GUI-mode relative paths there both for
         * double-click launches and for `open --args browser ...` testing.
         */
        chdir_for_app_bundle();
        return browser_command(argc - 2, argv + 2);
    }
    if (strcmp(command, "oksa") == 0) return oksa_command(argc - 2, argv + 2);
    if (strcmp(command, "run") == 0) {
        if (argc < 3) return fail("run expects a file path");
        return run_file(argv[2]);
    }
    if (strcmp(command, "eval") == 0) {
        if (argc < 3) return fail("eval expects a source string");
        StrBuf source;
        sb_init(&source);
        for (int i = 2; i < argc; i++) {
            if (i > 2) sb_append_char(&source, ' ');
            sb_append(&source, argv[i]);
        }
        int status = execute_source(source.data, source.len);
        sb_free(&source);
        return status;
    }
    if (strcmp(command, "serve") == 0) {
        unsigned port = DEFAULT_PORT;
        const char *env_port = getenv("JUNIPER_PORT");
        parse_u16(env_port, &port);
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--port") == 0) {
                if (i + 1 >= argc) return fail("`--port` expects a number");
                if (!parse_u16(argv[i + 1], &port))
                    return fail("`--port` expects a number");
                i++;
            } else {
                StrBuf message;
                sb_init(&message);
                sb_appendf(&message, "unknown serve option `%s`", argv[i]);
                int status = fail(message.data);
                sb_free(&message);
                return status;
            }
        }
        return server_serve(port);
    }
    StrBuf message;
    sb_init(&message);
    sb_appendf(&message, "unknown command `%s`", command);
    fprintf(stderr, "Juniper error [line 1]: %s\n", message.data);
    sb_free(&message);
    fputs(USAGE, stderr);
    return 1;
}
