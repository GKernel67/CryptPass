/*
 * CryptPass host simulator.
 *
 *   cryptpass_sim [--state DIR] [--shots DIR] [--devkey] [--kdf-ms N] [--script FILE]
 *
 * Without --script, commands are read from stdin (interactive): after each
 * command the screen is saved to <shots>/live.png and the screen name printed.
 * All hardware is MOCKED (see docs/TEST_PLAN.md).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"
#include "sim_script.h"

int main(int argc, char **argv)
{
    const char *state = NULL, *shots = ".", *script = NULL;
    bool devkey = false;
    long kdf_ms = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--state") && i + 1 < argc) state = argv[++i];
        else if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots = argv[++i];
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(argv[i], "--kdf-ms") && i + 1 < argc) kdf_ms = atol(argv[++i]);
        else if (!strcmp(argv[i], "--devkey")) devkey = true;
        else {
            fprintf(stderr, "usage: %s [--state DIR] [--shots DIR] [--devkey] [--kdf-ms N] [--script FILE]\n", argv[0]);
            return 2;
        }
    }
    sim_init(state);
    sim_set_device_key(devkey);
    sim_ui_start();
    cp_ui_set_kdf_target((uint32_t)kdf_ms);

    FILE *in = script ? fopen(script, "r") : stdin;
    if (!in) {
        perror(script);
        return 1;
    }
    char line[512], err[256];
    int lineno = 0, rc = 0;
    if (!script) printf("CryptPass simulator. Commands: type/key/wait/shot/expect/power. Ctrl-D quits.\n> ");
    while (fgets(line, sizeof(line), in)) {
        lineno++;
        if (!sim_script_line(line, shots, err, sizeof(err))) {
            fprintf(stderr, "%s:%d: %s\n", script ? script : "stdin", lineno, err);
            rc = 1;
            if (script) break;
        }
        if (!script) {
            char p[512];
            snprintf(p, sizeof(p), "%s/live.png", shots);
            sim_save_png(p);
            printf("[%s] %s\n> ", cp_ui_screen_name(), cp_ui_toast());
            fflush(stdout);
        }
    }
    if (script) fclose(in);
    sim_shutdown();
    return rc;
}
