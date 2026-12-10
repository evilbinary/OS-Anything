#ifndef OA_SCHED_H
#define OA_SCHED_H

typedef struct {
    int id;
    int arrival;
    int work;
    int remaining;
    int started;
    int first_run;
    int completion;
} oa_task_t;

void sched_init(oa_task_t *tasks, int n);
int  sched_pick_next(int now, int current);
void sched_on_spawn(int now, int task_id);
void sched_on_tick(int now, int task_id);
void sched_on_exit(int now, int task_id);

#endif
