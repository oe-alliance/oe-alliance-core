/*
 * wetek-btaddr - give the Bluetooth controller of the WeTek Play 2 an address
 *
 * The BCM4330 of the box has no Bluetooth address of its own: it reports
 * the Broadcom default 43:30:B1:00:00:00, which btbcm rejects, so the kernel
 * keeps hci0 unconfigured and bluetoothd never sees it. Set a public address
 * through the management interface (MGMT_OP_SET_PUBLIC_ADDRESS); the kernel
 * writes it to the chip and brings the controller up.
 *
 * The address is the factory MAC of eth0 plus one. The WeTek u-boot reads
 * that MAC from the key storage of the box and boot.ini passes it as mac=,
 * so it is unique per box and stays the same across reinstalls.
 *
 * Usage: wetek-btaddr [hciN] [address]
 *
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define BTPROTO_HCI		1
#define HCI_DEV_NONE		0xffff
#define HCI_CHANNEL_CONTROL	3

#define MGMT_OP_SET_PUBLIC_ADDRESS	0x0039
#define MGMT_EV_CMD_COMPLETE		0x0001
#define MGMT_EV_CMD_STATUS		0x0002

#define MGMT_STATUS_SUCCESS		0x00
#define MGMT_STATUS_BUSY		0x0a
#define MGMT_STATUS_REJECTED		0x0b
#define MGMT_STATUS_INVALID_INDEX	0x11

#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 31
#endif

struct sockaddr_hci {
	sa_family_t hci_family;
	unsigned short hci_dev;
	unsigned short hci_channel;
};

struct mgmt_hdr {
	uint16_t opcode;
	uint16_t index;
	uint16_t len;
} __attribute__((packed));

static int parse_addr(const char *s, uint8_t a[6])
{
	unsigned int b[6];
	char end;

	if (sscanf(s, "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3],
		   &b[4], &b[5], &end) != 6)
		return -1;
	for (int i = 0; i < 6; i++)
		a[i] = b[i];
	return 0;
}

/* mac= on the kernel command line, last byte plus one */
static int addr_from_cmdline(uint8_t a[6])
{
	char buf[4096], *tok, *save;
	FILE *f = fopen("/proc/cmdline", "r");
	size_t n;

	if (!f)
		return -1;
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	for (tok = strtok_r(buf, " \n", &save); tok; tok = strtok_r(NULL, " \n", &save)) {
		if (strncmp(tok, "mac=", 4) || parse_addr(tok + 4, a))
			continue;
		a[5]++;
		return 0;
	}
	return -1;
}

static long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* one MGMT_OP_SET_PUBLIC_ADDRESS: its status, -1 without an answer */
static int set_public_address(int fd, int index, const uint8_t a[6])
{
	struct {
		struct mgmt_hdr hdr;
		uint8_t addr[6];
	} __attribute__((packed)) cmd;
	uint8_t buf[512];
	long deadline;

	cmd.hdr.opcode = MGMT_OP_SET_PUBLIC_ADDRESS;	/* little endian host */
	cmd.hdr.index = index;
	cmd.hdr.len = sizeof(cmd.addr);
	for (int i = 0; i < 6; i++)
		cmd.addr[i] = a[5 - i];			/* bdaddr_t is reversed */
	if (write(fd, &cmd, sizeof(cmd)) != sizeof(cmd))
		return -1;

	/* other events may come first; wait for the answer to our command */
	deadline = now_ms() + 2000;
	for (;;) {
		struct pollfd p = { fd, POLLIN, 0 };
		long left = deadline - now_ms();
		struct mgmt_hdr *h = (struct mgmt_hdr *)buf;
		ssize_t n;

		if (left <= 0 || poll(&p, 1, left) <= 0)
			return -1;
		n = read(fd, buf, sizeof(buf));
		if (n < (ssize_t)sizeof(*h) + 3 || h->index != index ||
		    (h->opcode != MGMT_EV_CMD_COMPLETE && h->opcode != MGMT_EV_CMD_STATUS) ||
		    (buf[6] | buf[7] << 8) != MGMT_OP_SET_PUBLIC_ADDRESS)
			continue;
		return buf[8];
	}
}

int main(int argc, char **argv)
{
	const char *dev = argc > 1 ? argv[1] : "hci0";
	struct sockaddr_hci sa = { AF_BLUETOOTH, HCI_DEV_NONE, HCI_CHANNEL_CONTROL };
	uint8_t a[6];
	long deadline;
	int index, fd, status;

	if (strncmp(dev, "hci", 3) || (index = atoi(dev + 3)) < 0) {
		fprintf(stderr, "wetek-btaddr: bad device %s\n", dev);
		return 2;
	}
	if (argc > 2 ? parse_addr(argv[2], a) : addr_from_cmdline(a)) {
		fprintf(stderr, "wetek-btaddr: no address (mac= missing)\n");
		return 1;
	}

	fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
	if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		perror("wetek-btaddr: management socket");
		return 1;
	}

	/*
	 * udev runs this when hci0 registers, while the driver still loads
	 * the firmware: the kernel answers "invalid index" during the setup
	 * and "rejected" while the controller is powered for it.
	 */
	deadline = now_ms() + 15000;
	for (;;) {
		status = set_public_address(fd, index, a);
		if (status == MGMT_STATUS_SUCCESS)
			break;
		if ((status != MGMT_STATUS_REJECTED && status != MGMT_STATUS_INVALID_INDEX &&
		     status != MGMT_STATUS_BUSY && status != -1) || now_ms() > deadline) {
			fprintf(stderr, "wetek-btaddr: %s: status %d\n", dev, status);
			return 1;
		}
		usleep(200000);
	}
	close(fd);
	printf("wetek-btaddr: %s: %02X:%02X:%02X:%02X:%02X:%02X\n", dev,
	       a[0], a[1], a[2], a[3], a[4], a[5]);
	return 0;
}
