/*
 * sysctlbyname() for the host test of tools/sysctl-read.c.  The replies
 * come from the file named by SR_STUB, one directive per line, taken in
 * turn; the last reply line repeats:
 *   ok <len> [<int>]   success with a reply of len bytes (the int, 4 bytes)
 *   err <NAME>         failure with ENXIO, ENOENT, ENOMEM, EPERM or EINVAL
 *   mark               create the file SR_STUB_MARK (uses no call)
 *   unmark             remove it again (uses no call)
 * A read with a buffer shorter than the reply gets ENOMEM; a call with no
 * buffer reports the length only; a write is appended to SR_STUB_WRITES.
 * SR_STUB_CALLS gets one line per call: "<oid> <bufsize|probe|write>".
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/sysctl.h>

#define	MAXLINES	256

static char lines[MAXLINES][96];
static int nLines, pos, loaded;

static void
load(void)
{
	const char *path = getenv("SR_STUB");
	FILE *f = path != NULL ? fopen(path, "r") : NULL;

	loaded = 1;
	if (f == NULL)
		return;
	while (nLines < MAXLINES && fgets(lines[nLines], 96, f) != NULL)
		nLines++;
	fclose(f);
}

static void
logLine(const char *envName, const char *fmt, const char *a, const char *b)
{
	const char *path = getenv(envName);
	FILE *f = path != NULL ? fopen(path, "a") : NULL;

	if (f == NULL)
		return;
	fprintf(f, fmt, a, b);
	fclose(f);
}

/* The reply line for this call; mark and unmark lines are acted on first. */
static const char *
nextReply(void)
{
	const char *mark = getenv("SR_STUB_MARK");
	FILE *m;

	if (!loaded)
		load();
	while (pos < nLines - 1 && (strncmp(lines[pos], "mark", 4) == 0 ||
	    strncmp(lines[pos], "unmark", 6) == 0)) {
		if (mark != NULL) {
			if (lines[pos][0] == 'm' && (m = fopen(mark, "w")) != NULL)
				fclose(m);
			else if (lines[pos][0] == 'u')
				unlink(mark);
		}
		pos++;
	}
	if (nLines == 0)
		return ("ok 4 0");
	if (pos < nLines - 1)
		return (lines[pos++]);
	return (lines[nLines - 1]);
}

int
sysctlbyname(const char *name, void *oldp, size_t *oldlenp,
    const void *newp, size_t newlen)
{
	char word[16] = "", arg[16] = "", what[32];
	const char *reply = nextReply();
	int len = 4, val = 0;

	if (newp != NULL)
		snprintf(what, sizeof(what), "write");
	else if (oldp == NULL)
		snprintf(what, sizeof(what), "probe");
	else
		snprintf(what, sizeof(what), "%zu", *oldlenp);
	logLine("SR_STUB_CALLS", "%s %s\n", name, what);
	if (newp != NULL) {
		char text[128];

		snprintf(text, sizeof(text), "%.*s", (int)newlen,
		    (const char *)newp);
		logLine("SR_STUB_WRITES", "%s%s\n", text, "");
	}
	sscanf(reply, "%15s %15s", word, arg);
	if (strcmp(word, "err") == 0) {
		if (strcmp(arg, "ENXIO") == 0)
			errno = ENXIO;
		else if (strcmp(arg, "ENOENT") == 0)
			errno = ENOENT;
		else if (strcmp(arg, "ENOMEM") == 0)
			errno = ENOMEM;
		else if (strcmp(arg, "EPERM") == 0)
			errno = EPERM;
		else
			errno = EINVAL;
		return (-1);
	}
	sscanf(reply, "%*s %d %d", &len, &val);
	if (newp != NULL)
		return (0);
	if (oldp == NULL) {
		*oldlenp = (size_t)len;
		return (0);
	}
	if (*oldlenp < (size_t)len) {
		errno = ENOMEM;
		return (-1);
	}
	memset(oldp, 0, (size_t)len);
	if (len == 4)
		memcpy(oldp, &val, 4);
	*oldlenp = (size_t)len;
	return (0);
}
