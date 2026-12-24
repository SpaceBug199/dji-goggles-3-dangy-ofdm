/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* par.h: work on one picture shared by a few threads: par_run() calls fn(arg, 0..n-1), the caller works too, and returns
 * when all are done. One caller at a time. */
#ifndef OFDM_PAR_H
#define OFDM_PAR_H
#include <pthread.h>

#define PAR_MAX 4                       /* threads with the caller */
typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t  go, done;
    pthread_t       th[PAR_MAX - 1];
    int             threads, stop, working;
    unsigned        turn;
    void          (*fn)(void *, int);
    void           *arg;
    int             n, next;            /* next: atomic */
} par_t;

static inline void par_share(par_t *p, void (*fn)(void *, int), void *arg, int n) {
    for (int i; (i = __atomic_fetch_add(&p->next, 1, __ATOMIC_RELAXED)) < n;) fn(arg, i);
}
static inline void *par_thread(void *a) {
    par_t *p = a;
    unsigned seen = 0;
    pthread_mutex_lock(&p->mu);
    for (;;) {
        while (!p->stop && p->turn == seen) pthread_cond_wait(&p->go, &p->mu);
        if (p->stop) break;
        seen = p->turn;
        void (*const fn)(void *, int) = p->fn;
        void *const arg = p->arg;
        const int n = p->n;
        pthread_mutex_unlock(&p->mu);
        par_share(p, fn, arg, n);
        pthread_mutex_lock(&p->mu);
        if (--p->working == 0) pthread_cond_signal(&p->done);
    }
    pthread_mutex_unlock(&p->mu);
    return NULL;
}
static inline void par_open(par_t *p, int threads) {           /* fewer when they cannot be had: the caller always works */
    *p = (par_t){ .mu = PTHREAD_MUTEX_INITIALIZER, .go = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER };
    if (threads > PAR_MAX) threads = PAR_MAX;
    while (p->threads < threads - 1 && pthread_create(&p->th[p->threads], NULL, par_thread, p) == 0) p->threads++;
}
static inline void par_run(par_t *p, void (*fn)(void *, int), void *arg, int n) {
    pthread_mutex_lock(&p->mu);
    p->fn = fn; p->arg = arg; p->n = n;
    __atomic_store_n(&p->next, 0, __ATOMIC_RELAXED);
    p->working = p->threads;
    p->turn++;
    if (p->threads) pthread_cond_broadcast(&p->go);
    pthread_mutex_unlock(&p->mu);
    par_share(p, fn, arg, n);
    pthread_mutex_lock(&p->mu);
    while (p->working) pthread_cond_wait(&p->done, &p->mu);
    pthread_mutex_unlock(&p->mu);
}
static inline void par_close(par_t *p) {
    pthread_mutex_lock(&p->mu);
    p->stop = 1;
    pthread_cond_broadcast(&p->go);
    pthread_mutex_unlock(&p->mu);
    for (int i = 0; i < p->threads; i++) pthread_join(p->th[i], NULL);
    p->threads = 0;
}
#endif
