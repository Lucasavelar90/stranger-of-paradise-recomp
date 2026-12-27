/* Reuse only Android host threads. The game still gets a new record, TCB,
 * guest stack, thread-local storage, destructors and join result for each job.
 * No task queue: nested collision jobs can spawn children even at capacity. */
static pthread_cond_t collision_done=PTHREAD_COND_INITIALIZER;
extern void collision_reset_modules(void);
extern void collision_reset_keys(void);
static void *host_start(void *);
typedef struct {
    pthread_cond_t ready;
    GuestThread *job;
    pthread_t tid;
    int idle;
} CollisionWorker;
static CollisionWorker workers[12];
static int nworkers;
static unsigned long dispatched;
static void *collision_loop(void *arg) {
    CollisionWorker *w=arg;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!w->job) pthread_cond_wait(&w->ready,&lock);
        GuestThread *job=w->job;
        w->job=NULL;
        pthread_mutex_unlock(&lock);
        guest_errno=0;errno=0;
        host_start(job);
        pthread_mutex_lock(&lock);
        w->idle=1;
    }
    return NULL;
}
static int collision_start(GuestThread *t,pthread_attr_t *attr) {
    if (t->host_entry || t->attr.stack_addr || t->attr.stack>DEFAULT_STACK ||
        (strcmp(t->name,"KTGLCollisionBpBuildSPT") &&
         strcmp(t->name,"KTGLCollisionBpBuildMainBAT") &&
         strcmp(t->name,"KTGLCollisionBpBuildSubBAT")) || getenv("SOP_DISABLE_POOL")) return 0;
    pthread_mutex_lock(&lock);
    CollisionWorker *w=NULL;
    for (int i=0;i<nworkers;i++) if (workers[i].idle) {w=&workers[i]; break;}
    if (!w && nworkers<12) {
        w=&workers[nworkers];
        if(pthread_cond_init(&w->ready,NULL))w=NULL;
        else if (pthread_create(&w->tid,attr,collision_loop,w)) {
            pthread_cond_destroy(&w->ready);w=NULL;
        } else {
            pthread_detach(w->tid); ++nworkers;
        }
    }
    if(w) {
        t->pooled=1; t->host=w->tid;
        w->idle=0; w->job=t;
        ++created; ++dispatched;
        if ((dispatched&2047)==1) fprintf(stderr,"Collision pool: %lu jobs, %d workers\n",dispatched,nworkers);
        pthread_cond_signal(&w->ready);
    }
    pthread_mutex_unlock(&lock);return w!=NULL;
}
