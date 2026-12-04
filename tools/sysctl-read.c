/*
 * sysctl-read: call sysctlbyname() on one OID in a loop and count what
 * comes back, so that an error shows up.  sysctl(8) prints nothing when a
 * read fails, which hides the ENXIO that hw.cywfm.chip_state, btc_mode and
 * the write forms of fw_get return from the start of an unload.
 *
 * Build on the board (FreeBSD base only):  cc -O2 -o sysctl-read tools/sysctl-read.c
 *
 * Usage: sysctl-read [-n count] [-t seconds] [-b bytes] [-p] [-w text]
 *                    [-m marker] [-i usec] [-v] oid
 *   -n count    stop after count calls (0: no limit; default 1 without -t)
 *   -t seconds  stop after that many seconds
 *   -b bytes    size of the buffer for a read (default 4096); a buffer that
 *               is too small gives ENOMEM
 *   -p          size probe only: call with no buffer and report the length
 *   -w text     write text to the OID (like `sysctl oid=text`, no buffer)
 *   -m marker   count in phase "in" while the file marker exists, else
 *               in phase "out"; without -m the phase is "all"
 *   -i usec     sleep between calls
 *   -v          for an ok reply of 4 bytes also show the integer (value=N)
 * SIGINT and SIGTERM end the loop; the counts are printed either way.
 *
 * Output, one line per distinct outcome:
 *   phase=in result=ENXIO count=306
 *   phase=out result=ok len=4 value=-1 count=120
 * result is ok, ENXIO, ENOENT, ENOMEM, EPERM or other (then errno=N).
 * Exit status 0 when the loop ran, 2 for a usage error.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysctl.h>

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define	MAXOUTCOME	64

struct outcome {
	int phase;		/* 0 all, 1 out, 2 in */
	int err;		/* 0 for ok */
	long len;		/* reply length, ok only */
	int hasValue;
	int value;
	unsigned long count;
};

static struct outcome table[MAXOUTCOME];
static int used;
static unsigned long untracked;
static volatile sig_atomic_t stop;

static void
onSignal(int sig)
{
	(void)sig;
	stop = 1;
}

static void
record(int phase, int err, long len, int hasValue, int value)
{
	struct outcome *o;
	int k;

	for (k = 0; k < used; k++) {
		o = &table[k];
		if (o->phase == phase && o->err == err && o->len == len &&
		    o->hasValue == hasValue && o->value == value) {
			o->count++;
			return;
		}
	}
	if (used == MAXOUTCOME) {
		untracked++;
		return;
	}
	o = &table[used++];
	o->phase = phase;
	o->err = err;
	o->len = len;
	o->hasValue = hasValue;
	o->value = value;
	o->count = 1;
}

static const char *
resultName(int err)
{
	switch (err) {
	case 0:
		return ("ok");
	case ENXIO:
		return ("ENXIO");
	case ENOENT:
		return ("ENOENT");
	case ENOMEM:
		return ("ENOMEM");
	case EPERM:
		return ("EPERM");
	default:
		return ("other");
	}
}

static void
report(int useMarker)
{
	static const char *const phaseName[] = { "all", "out", "in" };
	const struct outcome *o;
	int k;

	for (k = 0; k < used; k++) {
		o = &table[k];
		printf("phase=%s result=%s", phaseName[o->phase],
		    resultName(o->err));
		if (o->err == 0)
			printf(" len=%ld", o->len);
		else if (strcmp(resultName(o->err), "other") == 0)
			printf(" errno=%d", o->err);
		if (o->hasValue)
			printf(" value=%d", o->value);
		printf(" count=%lu\n", o->count);
	}
	if (untracked != 0)
		printf("phase=%s result=untracked count=%lu\n",
		    useMarker ? "out" : "all", untracked);
	fflush(stdout);
}

static int
usage(void)
{
	fprintf(stderr, "usage: sysctl-read [-n count] [-t seconds] "
	    "[-b bytes] [-p] [-w text] [-m marker] [-i usec] [-v] oid\n");
	return (2);
}

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((double)ts.tv_sec + (double)ts.tv_nsec / 1e9);
}

int
main(int argc, char **argv)
{
	const char *oid, *text = NULL, *marker = NULL;
	unsigned long count = 0, done = 0;
	double seconds = 0, start;
	long bufSize = 4096, usec = 0;
	int ch, probe = 0, showValue = 0, haveCount = 0;
	char *buf;
	struct sigaction sa;
	struct stat sb;

	while ((ch = getopt(argc, argv, "n:t:b:pw:m:i:v")) != -1) {
		switch (ch) {
		case 'n':
			count = strtoul(optarg, NULL, 10);
			haveCount = 1;
			break;
		case 't':
			seconds = atof(optarg);
			break;
		case 'b':
			bufSize = atol(optarg);
			break;
		case 'p':
			probe = 1;
			break;
		case 'w':
			text = optarg;
			break;
		case 'm':
			marker = optarg;
			break;
		case 'i':
			usec = atol(optarg);
			break;
		case 'v':
			showValue = 1;
			break;
		default:
			return (usage());
		}
	}
	if (optind != argc - 1 || bufSize < 1 || (text != NULL && probe))
		return (usage());
	oid = argv[optind];
	if (!haveCount && seconds <= 0)
		count = 1;
	buf = malloc((size_t)bufSize);
	if (buf == NULL)
		return (1);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = onSignal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	start = now();
	while (!stop && (count == 0 || done < count) &&
	    (seconds <= 0 || now() - start < seconds)) {
		size_t len = (size_t)bufSize;
		int phase = 0, rc, err = 0, hasValue = 0, value = 0;

		if (marker != NULL)
			phase = stat(marker, &sb) == 0 ? 2 : 1;
		if (text != NULL)
			rc = sysctlbyname(oid, NULL, NULL, text, strlen(text));
		else if (probe)
			rc = sysctlbyname(oid, NULL, &len, NULL, 0);
		else
			rc = sysctlbyname(oid, buf, &len, NULL, 0);
		if (rc != 0)
			err = errno;
		else if (showValue && text == NULL && !probe &&
		    len == sizeof(int)) {
			memcpy(&value, buf, sizeof(int));
			hasValue = 1;
		}
		record(phase, err, err == 0 && text == NULL ? (long)len : 0,
		    hasValue, value);
		done++;
		if (usec > 0)
			usleep((useconds_t)usec);
	}
	report(marker != NULL);
	free(buf);
	return (0);
}
