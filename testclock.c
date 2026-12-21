/* testclock: check that taskdelay goes by the time that passes when the
 * system's clock is set back an hour. It is silent and exits 0 when the
 * check passes, or when the system has no other clock to go by.
 */

/* Some systems declare gettimeofday with a struct timezone*, which the
 * one below would contradict.
 */
#define gettimeofday libcgettimeofday
#include <sys/time.h>
#undef gettimeofday
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <task.h>

#ifndef CLOCK_MONOTONIC

void
taskmain(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	taskexitall(0);
}

#else

enum {
	STACK = 32768,
	DELAY = 20,	/* ms that the sleeper asks for */
	HOUR = 60*60,	/* seconds */
	TIMEOUT = 30	/* seconds before a hang fails the test */
};

static Channel *c;
static int setback;	/* the system's clock has been set back an hour */

/* The time that passes, a millisecond each time a clock is read. */
static void
passed(time_t *sec, long *usec)
{
	static long ms;

	ms++;
	*sec = ms/1000;
	*usec = ms%1000 * 1000;
}

/* These clocks take the place of the C library's in this program and in
 * the libtask linked into it.
 */
int
gettimeofday(struct timeval *tv, void *tz)
{
	long usec;

	(void)tz;
	passed(&tv->tv_sec, &usec);
	tv->tv_usec = usec;
	tv->tv_sec += 1000000000 - (setback ? HOUR : 0);
	return 0;
}

int
clock_gettime(clockid_t id, struct timespec *ts)
{
	long usec;

	passed(&ts->tv_sec, &usec);
	ts->tv_nsec = usec*1000;
	if(id == CLOCK_REALTIME)
		ts->tv_sec += 1000000000 - (setback ? HOUR : 0);
	return 0;
}

static void
timeout(int sig)
{
	static char msg[] = "testclock: timed out\n";

	(void)sig;
	write(2, msg, sizeof msg - 1);
	_exit(1);
}

static void
sleeper(void *v)
{
	(void)v;
	chansendul(c, taskdelay(DELAY));
}

void
taskmain(int argc, char **argv)
{
	unsigned long ms;

	(void)argc;
	(void)argv;
	signal(SIGALRM, timeout);
	alarm(TIMEOUT);
	c = chancreate(sizeof(unsigned long), 0);
	taskcreate(sleeper, 0, STACK);
	/* the sleeper sets its deadline, and then the clock goes back */
	taskyield();
	setback = 1;
	ms = chanrecvul(c);
	if(ms < DELAY/2){
		fprintf(stderr, "testclock: a delay of %d ms took %lu ms\n", DELAY, ms);
		taskexitall(1);
	}
	taskexitall(0);
}

#endif
