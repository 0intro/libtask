/* testfdwait: check that fdwait wakes each task once, also when two
 * tasks wait on one descriptor, and when errno holds an old EEXIST, and
 * that it takes a regular file as ready. It is silent and exits 0 when
 * every check passes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <task.h>

enum {
	STACK = 32768,
	TIMEOUT = 10,	/* seconds before a hang fails the test */
	NOERR = -1	/* a waiter that leaves errno alone */
};

/* What a task waits for, the errno it waits with, and how often it has
 * woken.
 */
typedef struct Waiter Waiter;
struct Waiter {
	int	fd;
	int	err;
	int	woke;
};

static int failed;

static void
fail(char *what, int n)
{
	fprintf(stderr, "testfdwait: %s %d\n", what, n);
	failed = 1;
}

static void
timeout(int sig)
{
	static char msg[] = "testfdwait: timed out\n";

	(void)sig;
	write(2, msg, sizeof msg - 1);
	_exit(1);
}

static void
waittask(void *v)
{
	Waiter *w;

	w = v;
	if(w->err != NOERR)
		errno = w->err;
	fdwait(w->fd, 'r');
	w->woke++;
}

static int
nopen(void)
{
	int fd, n;

	n = 0;
	for(fd=0; fd<256; fd++)
		if(fcntl(fd, F_GETFD) >= 0)
			n++;
	return n;
}

/* Count the descriptors that epoll watches for this process: the poll
 * task's, and those of epoll descriptors that it was started with.
 */
static int
nwatched(void)
{
	int fd, n;
	char path[64], line[256];
	FILE *f;

	n = 0;
	for(fd=0; fd<256; fd++){
		snprintf(path, sizeof path, "/proc/self/fdinfo/%d", fd);
		if((f = fopen(path, "r")) == NULL)
			continue;
		while(fgets(line, sizeof line, f))
			if(strncmp(line, "tfd:", 4) == 0)
				n++;
		fclose(f);
	}
	return n;
}

/* A regular file is always ready. A task that reads one with fdread1,
 * which waits before each read, lets a task that waits on a pipe run.
 */
static void
checkfile(void)
{
	char name[] = "/tmp/testfdwait.XXXXXX", buf[1];
	Waiter w;
	int fd, i, n, p[2];

	if((fd = mkstemp(name)) < 0 || pipe(p) < 0){
		perror("testfdwait: mkstemp");
		taskexitall(1);
	}
	unlink(name);
	if(write(fd, "xyz", 3) != 3 || lseek(fd, 0, SEEK_SET) != 0 || write(p[1], "x", 1) != 1)
		fail("write to file", fd);
	w = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &w, STACK);
	for(i=0; i<3; i++)
		if((n = fdread1(fd, buf, 1)) != 1 || buf[0] != "xyz"[i])
			fail("fdread1 of a regular file gave", n);
	if(w.woke != 1){
		fprintf(stderr, "testfdwait: a task on a pipe woke %d times during 3 file reads, want 1\n", w.woke);
		failed = 1;
	}
	close(fd);
	close(p[0]);
	close(p[1]);
}

void
taskmain(int argc, char **argv)
{
	Waiter w[4];
	int i, n, n0, nfd, p[3][2];

	(void)argc;
	(void)argv;
	signal(SIGALRM, timeout);
	alarm(TIMEOUT);
	n0 = nwatched();
	for(i=0; i<3; i++)
		if(pipe(p[i]) < 0){
			perror("testfdwait: pipe");
			taskexitall(1);
		}
	/* open the poll task's own descriptor, if it has one */
	taskdelay(1);
	nfd = nopen();
	/* The second task on the first pipe finds it watched, and leaves
	 * EEXIST in errno for the third.
	 */
	w[0] = (Waiter){p[0][0], NOERR, 0};
	w[1] = (Waiter){p[0][0], NOERR, 0};
	w[2] = (Waiter){p[1][0], NOERR, 0};
	w[3] = (Waiter){p[2][0], EEXIST, 0};
	for(i=0; i<4; i++)
		taskcreate(waittask, &w[i], STACK);
	/* every one waits before the poll task polls again */
	taskyield();
	for(i=0; i<3; i++)
		if(write(p[i][1], "x", 1) != 1)
			fail("write to pipe", i);

	/* let a task that is readied twice run twice */
	for(n=0; n<100 && (!w[0].woke || !w[1].woke || !w[2].woke || !w[3].woke); n++)
		taskdelay(1);
	taskdelay(20);
	for(i=0; i<4; i++)
		if(w[i].woke != 1){
			fprintf(stderr, "testfdwait: task %d woke %d times, want 1\n", i, w[i].woke);
			failed = 1;
		}
	if((n = nopen() - nfd) != 0)
		fail("descriptors left open after every task woke:", n);
	if((n = nwatched() - n0) != 0)
		fail("descriptors still watched after every task woke:", n);
	checkfile();
	taskexitall(failed);
}
