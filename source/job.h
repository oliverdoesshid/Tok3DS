/*
 * job.h - one background worker.
 *
 * The screen stays alive while a list or a video downloads. One job runs
 * at a time; the worker lives on the New 3DS second core when it exists.
 */
#ifndef TOK3DS_JOB_H
#define TOK3DS_JOB_H

#include <stddef.h>

enum {
	JOB_IDLE = 0,
	JOB_RUN,
	JOB_OK,
	JOB_FAIL,
	JOB_CANCEL
};

int job_init(void);
void job_exit(void);

/* Start a request. Returns 0 when the worker took it. */
int job_json(const char *url);
int job_file(const char *url, const char *path, size_t maxBytes);

/* The state above. Wait until it is not JOB_RUN. */
int job_state(void);
const char *job_error(void);

/* JOB_OK only: the answer and its length. job_release frees it. */
char *job_buffer(void);
int job_length(void);
void job_release(void);

unsigned long long job_done_bytes(void);
unsigned long long job_total_bytes(void);

/* Stop the running job. */
void job_cancel(void);

#endif
