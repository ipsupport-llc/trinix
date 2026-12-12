/* Named virtio serial ports. The minor is the controller's port id. */
#define NVPORT 32
#ifdef __x86_64__
void vport_init(void);
void vport_tick(void);
char *vport_name(int id);
long vport_open(long id);
void vport_close(long id);
long vport_io(struct file *f, long va, long n, int write);
long vport_poll(long id);
long vport_chan(long id);
#else
#define vport_name(id) ((char *)0)
#define vport_open(id) (-ENXIO)
#define vport_close(id) ((void)0)
#define vport_io(f, va, n, write) (-ENXIO)
#define vport_poll(id) POLLERR
#define vport_chan(id) 0
#endif
