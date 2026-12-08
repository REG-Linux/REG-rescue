/*
 * rescue-key - wait for one key press and print what it means
 *
 * The rescue menu's input, so it works on a handheld with no keyboard. Reads
 * the terminal (arrows, Enter, Esc, any character) and, on the local console
 * only, every /dev/input/event* device: d-pad, hat, left stick, face buttons,
 * volume and power keys.
 *
 * Prints one of: UP DOWN LEFT RIGHT OK BACK, or "K<c>" for another
 * character typed on the terminal. With -t <seconds>, prints nothing and
 * exits 1 on timeout.
 *
 * Devices are opened fresh on every call, so a pad plugged in later works
 * and no stale events are replayed. Nothing is grabbed.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define MAX_DEV 32
#define BITS_PER_LONG (sizeof(long) * 8)
#define NLONGS(x) (((x) + BITS_PER_LONG - 1) / BITS_PER_LONG)
#define TEST_BIT(b, a) (((a)[(b) / BITS_PER_LONG] >> ((b) % BITS_PER_LONG)) & 1)

struct dev {
	int fd;
	/* stick axis state: -1, 0, +1, so a held stick fires once */
	int sx, sy;
	struct input_absinfo ax, ay;
	int has_ax, has_ay;
};

static struct dev devs[MAX_DEV];
static int ndev;
static struct termios saved;
static int tty_raw;

static void restore_tty(void)
{
	if (tty_raw)
		tcsetattr(0, TCSANOW, &saved);
	tty_raw = 0;
}

/* Ctrl+C must not leave the console without echo. */
static void on_signal(int sig)
{
	(void)sig;
	if (tty_raw)
		tcsetattr(0, TCSANOW, &saved);
	_exit(1);
}

/* Pads are only read when this runs on a local VT, so a second copy of the
 * menu over adb or serial does not also react to the device's buttons. */
static int on_local_console(void)
{
	const char *t = ttyname(0);
	if (!t)
		return 0;
	if (!strcmp(t, "/dev/console"))
		return 1;
	return !strncmp(t, "/dev/tty", 8) && t[8] >= '0' && t[8] <= '9';
}

static int stick_dir(const struct input_absinfo *a, int v)
{
	long range = (long)a->maximum - a->minimum;
	long center = ((long)a->maximum + a->minimum) / 2;
	if (range <= 0)
		return 0;
	if ((v - center) * 2 > range / 2)
		return 1;
	if ((center - v) * 2 > range / 2)
		return -1;
	return 0;
}

static int is_pad(int fd)
{
	unsigned long keys[NLONGS(KEY_MAX + 1)] = {0};
	unsigned long props[NLONGS(INPUT_PROP_MAX + 1)] = {0};

	if (ioctl(fd, EVIOCGPROP(sizeof(props)), props) >= 0 &&
	    (TEST_BIT(INPUT_PROP_ACCELEROMETER, props) || TEST_BIT(INPUT_PROP_POINTER, props) ||
	     TEST_BIT(INPUT_PROP_DIRECT, props)))
		return 0;
	if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0)
		return 0;
	if (TEST_BIT(BTN_TOUCH, keys))
		return 0;
	return TEST_BIT(BTN_SOUTH, keys) || TEST_BIT(BTN_EAST, keys) || TEST_BIT(BTN_TRIGGER, keys) ||
	       TEST_BIT(BTN_START, keys) || TEST_BIT(BTN_DPAD_UP, keys);
}

static void open_devices(void)
{
	DIR *d = opendir("/dev/input");
	struct dirent *e;
	if (!d)
		return;
	while ((e = readdir(d)) && ndev < MAX_DEV) {
		char path[300];
		unsigned long evbits[NLONGS(EV_MAX + 1)] = {0};
		unsigned long absbits[NLONGS(ABS_MAX + 1)] = {0};
		struct dev *v = &devs[ndev];

		if (strncmp(e->d_name, "event", 5))
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		v->fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (v->fd < 0)
			continue;
		if (ioctl(v->fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0 ||
		    !(TEST_BIT(EV_KEY, evbits) || TEST_BIT(EV_ABS, evbits))) {
			close(v->fd);
			continue;
		}
		v->has_ax = v->has_ay = 0;
		v->sx = v->sy = 0;
		/* X/Y count as a stick only on a pad: motion sensors and
		 * touchpads report them too, and tilting or touching must not
		 * move the menu */
		if (TEST_BIT(EV_ABS, evbits) && is_pad(v->fd) &&
		    ioctl(v->fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits) >= 0) {
			/* start from where the stick is now: one already pushed
			 * must come back to the centre before it counts */
			if (TEST_BIT(ABS_X, absbits) && ioctl(v->fd, EVIOCGABS(ABS_X), &v->ax) >= 0) {
				v->has_ax = 1;
				v->sx = stick_dir(&v->ax, v->ax.value);
			}
			if (TEST_BIT(ABS_Y, absbits) && ioctl(v->fd, EVIOCGABS(ABS_Y), &v->ay) >= 0) {
				v->has_ay = 1;
				v->sy = stick_dir(&v->ay, v->ay.value);
			}
		}
		ndev++;
	}
	closedir(d);
}

/* Arrows, Enter and Esc are left out: on the local VT the console already
 * turns those into terminal input, from a keyboard or from a pad that
 * reports them, and counting them here too would act on one press twice. */
static const char *map_key(int code, int value)
{
	/* repeats only for moving, so a held button never confirms twice */
	int repeat = value == 2;
	if (value != 1 && !repeat)
		return NULL;

	switch (code) {
	case BTN_DPAD_UP: case KEY_VOLUMEUP:
		return "UP";
	case BTN_DPAD_DOWN: case KEY_VOLUMEDOWN:
		return "DOWN";
	case BTN_DPAD_LEFT:
		return "LEFT";
	case BTN_DPAD_RIGHT:
		return "RIGHT";
	}
	if (repeat)
		return NULL;

	switch (code) {
	/* A, whichever face button a board calls it, plus Start and Power */
	case KEY_POWER: case BTN_SOUTH: case BTN_EAST: case BTN_START:
		return "OK";
	case KEY_BACK: case BTN_SELECT: case BTN_WEST: case BTN_NORTH: case BTN_MODE:
		return "BACK";
	}
	/* Generic USB/HID pads number their buttons (BTN_TRIGGER, BTN_THUMB...)
	 * with no telling which is A: any of them selects. Safe, since every
	 * Yes/No starts on No. */
	if (code >= BTN_JOYSTICK && code <= BTN_DEAD)
		return "OK";
	return NULL;
}

static const char *map_abs(struct dev *v, int code, int value)
{
	int dir;
	switch (code) {
	case ABS_HAT0Y:
		return value < 0 ? "UP" : value > 0 ? "DOWN" : NULL;
	case ABS_HAT0X:
		return value < 0 ? "LEFT" : value > 0 ? "RIGHT" : NULL;
	case ABS_Y:
		if (!v->has_ay)
			return NULL;
		dir = stick_dir(&v->ay, value);
		if (dir == v->sy)
			return NULL;
		v->sy = dir;
		return dir < 0 ? "UP" : dir > 0 ? "DOWN" : NULL;
	case ABS_X:
		if (!v->has_ax)
			return NULL;
		dir = stick_dir(&v->ax, value);
		if (dir == v->sx)
			return NULL;
		v->sx = dir;
		return dir < 0 ? "LEFT" : dir > 0 ? "RIGHT" : NULL;
	}
	return NULL;
}

/* One read from the terminal, escape sequences included. */
static int read_tty(char *out, size_t outsz)
{
	unsigned char c, seq[8];
	int n = 0;
	struct pollfd p = { .fd = 0, .events = POLLIN };

	if (read(0, &c, 1) != 1)
		return -1;
	if (c == '\r' || c == '\n') {
		snprintf(out, outsz, "OK");
		return 0;
	}
	if (c != 27) {
		snprintf(out, outsz, "K%c", c);
		return 0;
	}
	/* a lone Esc, or the start of an arrow key */
	while (n < (int)sizeof(seq) && poll(&p, 1, 50) > 0 && read(0, &seq[n], 1) == 1) {
		n++;
		/* the final byte; the 'O' or '[' that opens the sequence is not */
		if (n >= 2 && ((seq[n - 1] >= 'A' && seq[n - 1] <= 'Z') || seq[n - 1] == '~'))
			break;
	}
	if (n == 0) {
		snprintf(out, outsz, "BACK");
		return 0;
	}
	if (n >= 2 && (seq[0] == '[' || seq[0] == 'O')) {
		switch (seq[n - 1]) {
		case 'A': snprintf(out, outsz, "UP"); return 0;
		case 'B': snprintf(out, outsz, "DOWN"); return 0;
		case 'C': snprintf(out, outsz, "RIGHT"); return 0;
		case 'D': snprintf(out, outsz, "LEFT"); return 0;
		}
	}
	return 1; /* other sequence (F-keys, Home...): ignored */
}

int main(int argc, char **argv)
{
	struct pollfd pfd[MAX_DEV + 1];
	char out[16];
	int timeout = -1;
	int tty = isatty(0);

	if (argc == 3 && !strcmp(argv[1], "-t"))
		timeout = atoi(argv[2]) * 1000;

	if (tty) {
		struct termios raw;
		if (tcgetattr(0, &saved) == 0) {
			raw = saved;
			raw.c_lflag &= ~(ICANON | ECHO);
			raw.c_cc[VMIN] = 1;
			raw.c_cc[VTIME] = 0;
			signal(SIGINT, on_signal);
			signal(SIGTERM, on_signal);
			signal(SIGHUP, on_signal);
			if (tcsetattr(0, TCSANOW, &raw) == 0)
				tty_raw = 1;
		}
		if (on_local_console())
			open_devices();
	}

	pfd[0].fd = 0;
	pfd[0].events = POLLIN;
	for (int i = 0; i < ndev; i++) {
		pfd[i + 1].fd = devs[i].fd;
		pfd[i + 1].events = POLLIN;
	}

	for (;;) {
		int r = poll(pfd, ndev + 1, timeout);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0) {
			restore_tty();
			return 1;
		}
		if (pfd[0].revents & (POLLIN | POLLHUP)) {
			int t = read_tty(out, sizeof(out));
			if (t < 0) {
				restore_tty();
				return 1;
			}
			if (t == 0)
				break;
		}
		for (int i = 0; i < ndev; i++) {
			struct input_event ev[32];
			ssize_t n;
			if (!(pfd[i + 1].revents & POLLIN))
				continue;
			n = read(devs[i].fd, ev, sizeof(ev));
			for (int j = 0; j < (int)(n / (ssize_t)sizeof(ev[0])); j++) {
				const char *s = NULL;
				if (ev[j].type == EV_KEY)
					s = map_key(ev[j].code, ev[j].value);
				else if (ev[j].type == EV_ABS)
					s = map_abs(&devs[i], ev[j].code, ev[j].value);
				if (s) {
					snprintf(out, sizeof(out), "%s", s);
					goto done;
				}
			}
			/* an unplugged pad: stop polling it */
			if (n < 0 && errno == ENODEV)
				pfd[i + 1].fd = -1;
		}
	}
done:
	restore_tty();
	printf("%s\n", out);
	return 0;
}
