/* testfdwait: check that fdwait wakes each task once, also when two
 * tasks wait on one descriptor, when errno holds an old EEXIST, and when
 * another task closes the descriptor or gets its number again, and when
 * no descriptor is left, and that it takes a regular file and a closed
 * descriptor as ready. It is silent and exits 0 when every check passes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/resource.h>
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

static void
waiterror(void *v)
{
	Waiter *w;

	w = v;
	fdwait(w->fd, 'e');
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

static void
makepipe(int *p)
{
	if(pipe(p) < 0){
		perror("testfdwait: pipe");
		taskexitall(1);
	}
}

/* Give two tasks time to wake, and then time to run twice to one that
 * is readied twice.
 */
static void
checkwoke(char *what, Waiter *a, Waiter *b)
{
	int n;

	for(n=0; n<100 && (!a->woke || !b->woke); n++)
		taskdelay(1);
	taskdelay(20);
	if(a->woke != 1 || b->woke != 1){
		fprintf(stderr, "testfdwait: %s: tasks woke %d and %d times, want 1 and 1\n", what, a->woke, b->woke);
		failed = 1;
	}
}

/* Close a descriptor on which two tasks wait. Under epoll, data wakes
 * one of them, and the other waits on for an error. Under poll, the
 * close wakes both.
 */
static void
checkclose(void)
{
	Waiter r, e;
	int p[2];

	makepipe(p);
	r = (Waiter){p[0], NOERR, 0};
	e = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &r, STACK);
	taskcreate(waiterror, &e, STACK);
	taskdelay(5);
	close(p[0]);
	write(p[1], "x", 1);
	taskdelay(20);
	close(p[1]);
	checkwoke("closed descriptor", &r, &e);
}

static int oldpipe[2], newpipe[2];

/* Wait on a pipe, put newpipe in the place of oldpipe, and wait on it. */
static void
replacer(void *v)
{
	Waiter *w;

	w = v;
	fdwait(w->fd, 'r');
	close(oldpipe[0]);
	makepipe(newpipe);
	fdwait(newpipe[0], 'r');
	w->woke++;
}

/* Two tasks are ready at once. The first to run closes the descriptor
 * of the second, and waits on a new one with the same number.
 */
static void
checkreuse(void)
{
	Waiter a, b;
	int p[2];

	makepipe(p);
	makepipe(oldpipe);
	a = (Waiter){oldpipe[0], NOERR, 0};
	b = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &a, STACK);
	taskcreate(replacer, &b, STACK);
	taskdelay(5);
	/* the replacer's pipe comes first, so that the replacer does */
	if(write(p[1], "x", 1) != 1 || write(oldpipe[1], "x", 1) != 1)
		fail("write to pipe", p[1]);
	taskdelay(20);
	if(write(newpipe[1], "x", 1) != 1)
		fail("write to pipe", newpipe[1]);
	checkwoke("reused descriptor", &a, &b);
	close(p[0]);
	close(p[1]);
	close(oldpipe[1]);
	close(newpipe[0]);
	close(newpipe[1]);
}

/* Close a descriptor on which two tasks wait, and have a third wait on
 * a new pipe with the same number. Under epoll, data in the old pipe
 * wakes the first task, and must leave the third waiting for its own.
 */
static void
checktaken(void)
{
	Waiter r, e, w;
	int p[2], q[2];

	makepipe(p);
	r = (Waiter){p[0], NOERR, 0};
	e = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &r, STACK);
	taskcreate(waiterror, &e, STACK);
	taskdelay(5);
	close(p[0]);
	makepipe(q);
	w = (Waiter){q[0], NOERR, 0};
	taskcreate(waittask, &w, STACK);
	taskdelay(5);
	write(p[1], "x", 1);
	taskdelay(20);
	if(write(q[1], "x", 1) != 1)
		fail("write to pipe", q[1]);
	checkwoke("descriptor with the number of a closed one", &r, &w);
	close(p[1]);
	close(q[1]);
	checkwoke("closed descriptor whose number is taken", &e, &e);
	close(q[0]);
}

/* Close a descriptor on which a task waits, while a dup of it is open.
 * Then two tasks wait on the dup, and the second of them waits by the
 * number of the closed one.
 */
static void
checkdup(void)
{
	Waiter a, b, c;
	char buf[1];
	int p[2], fd;

	makepipe(p);
	if((fd = dup(p[0])) < 0)
		fail("dup of", p[0]);
	a = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &a, STACK);
	taskdelay(5);
	close(p[0]);
	if(write(p[1], "x", 1) != 1)
		fail("write to pipe", p[1]);
	taskdelay(20);
	if(read(fd, buf, 1) != 1)
		fail("read from pipe", fd);
	b = (Waiter){fd, NOERR, 0};
	c = (Waiter){fd, NOERR, 0};
	taskcreate(waittask, &b, STACK);
	taskcreate(waittask, &c, STACK);
	taskdelay(5);
	if(write(p[1], "x", 1) != 1)
		fail("write to pipe", p[1]);
	checkwoke("dup of a closed descriptor", &b, &c);
	checkwoke("closed descriptor with a dup", &a, &a);
	close(fd);
	close(p[1]);
}

/* As checkdup, with the first task still waiting when the others wait on
 * the dup.
 */
static void
checkdupwait(void)
{
	Waiter a, b, c;
	int p[2], fd;

	makepipe(p);
	if((fd = dup(p[0])) < 0)
		fail("dup of", p[0]);
	a = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &a, STACK);
	taskdelay(5);
	close(p[0]);
	b = (Waiter){fd, NOERR, 0};
	c = (Waiter){fd, NOERR, 0};
	taskcreate(waittask, &b, STACK);
	taskcreate(waittask, &c, STACK);
	taskdelay(5);
	if(write(p[1], "x", 1) != 1)
		fail("write to pipe", p[1]);
	checkwoke("dup of a closed descriptor that is waited on", &b, &c);
	checkwoke("closed descriptor with a dup that is waited on", &a, &a);
	close(fd);
	close(p[1]);
}

/* A task waits on a descriptor, and another waits on the same number
 * while that belongs to a second pipe. The number is the first pipe's
 * again when the second task wakes.
 */
static void
checkback(void)
{
	Waiter a, b;
	int p[2], q[2], fd;

	makepipe(p);
	makepipe(q);
	if((fd = dup(p[0])) < 0)
		fail("dup of", p[0]);
	a = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &a, STACK);
	taskdelay(5);
	dup2(q[0], p[0]);
	b = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &b, STACK);
	taskdelay(5);
	dup2(fd, p[0]);
	if(write(q[1], "x", 1) != 1)
		fail("write to pipe", q[1]);
	taskdelay(20);
	if(write(p[1], "x", 1) != 1)
		fail("write to pipe", p[1]);
	checkwoke("descriptor that is given back", &a, &b);
	close(fd);
	close(p[0]);
	close(p[1]);
	close(q[0]);
	close(q[1]);
}

/* Close a descriptor on which a task waits, twice on one number. The
 * second pipe must lose its reader, though under epoll the first task
 * sleeps on.
 */
static void
checkhangup(void)
{
	static Waiter w[3];
	char buf[1];
	int p[2], q[2];

	makepipe(p);
	w[0] = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &w[0], STACK);
	taskdelay(5);
	close(p[0]);
	taskdelay(5);
	makepipe(q);
	w[1] = (Waiter){q[0], NOERR, 0};
	w[2] = (Waiter){q[0], NOERR, 0};
	taskcreate(waittask, &w[1], STACK);
	if(write(q[1], "x", 1) != 1)
		fail("write to pipe", q[1]);
	checkwoke("number of a closed descriptor", &w[1], &w[1]);
	if(read(q[0], buf, 1) != 1)
		fail("read from pipe", q[0]);
	taskcreate(waittask, &w[2], STACK);
	taskdelay(5);
	close(q[0]);
	if(write(q[1], "x", 1) != -1)
		fail("pipe closed during a wait still has a reader, writer", q[1]);
	taskdelay(5);
	close(p[1]);
	close(q[1]);
}

/* A task that waits on a descriptor already closed wakes, and learns of
 * it when it reads.
 */
static void
checkclosed(void)
{
	Waiter w;
	int p[2];

	makepipe(p);
	close(p[0]);
	close(p[1]);
	w = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &w, STACK);
	checkwoke("descriptor closed before the wait", &w, &w);
	w = (Waiter){-1, NOERR, 0};
	taskcreate(waittask, &w, STACK);
	checkwoke("negative descriptor", &w, &w);
}

/* Two tasks wait on one pipe when the process has no descriptor left. */
static void
checkfull(void)
{
	struct rlimit full, old;
	Waiter a, b;
	int fd, p[2];

	makepipe(p);
	if(getrlimit(RLIMIT_NOFILE, &old) < 0)
		fail("getrlimit gave", -1);
	fd = dup(p[0]);
	close(fd);
	full = old;
	full.rlim_cur = fd;
	if(setrlimit(RLIMIT_NOFILE, &full) < 0)
		fail("setrlimit to", fd);
	a = (Waiter){p[0], NOERR, 0};
	b = (Waiter){p[0], NOERR, 0};
	taskcreate(waittask, &a, STACK);
	taskcreate(waittask, &b, STACK);
	taskdelay(20);
	if(a.woke || b.woke)
		fail("wait without a spare descriptor ended early:", a.woke + b.woke);
	if(write(p[1], "x", 1) != 1)
		fail("write to pipe", p[1]);
	checkwoke("no spare descriptor", &a, &b);
	setrlimit(RLIMIT_NOFILE, &old);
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
	signal(SIGPIPE, SIG_IGN);
	alarm(TIMEOUT);
	n0 = nwatched();
	for(i=0; i<3; i++)
		makepipe(p[i]);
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
	checkclose();
	checkreuse();
	checktaken();
	checkdup();
	checkdupwait();
	checkback();
	checkhangup();
	checkclosed();
	checkfull();
	if((n = nopen() - nfd) != 0)
		fail("descriptors left open after every task woke:", n);
	if((n = nwatched() - n0) != 0)
		fail("descriptors still watched after every task woke:", n);
	checkfile();
	taskexitall(failed);
}
