#ifndef HTTPD_EVENTS_H
#define HTTPD_EVENTS_H

#define EV_READ 1
#define EV_WRITE 2
#define EV_END 4

struct watch {
    int index;                 /* private to the backend */
    int ready;
};

int event_add(struct watch *w, int fd, int interest);
void event_modify(struct watch *w, int interest);
void event_remove(struct watch *w);
int event_wait(int ms);

#endif
