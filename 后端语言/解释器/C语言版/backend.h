#ifndef JUNIPER_BACKEND_H
#define JUNIPER_BACKEND_H

#include "common.h"
#include "value.h"

typedef struct {
    char *output;
    size_t output_len;
    Value *last;
    size_t statements;
} RunReport;

/* 1 on success (report filled), 0 on a Juniper error (err filled). */
int juniper_run_source(const char *source, size_t len, RunReport *report,
                       JunErr *err);
void run_report_free(RunReport *report);

#endif
