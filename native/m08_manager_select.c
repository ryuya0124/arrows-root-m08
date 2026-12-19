// Select and verify the KernelSU-Next manager app ID after a temporary LKM load.
// The selected Next modules expose CHANGE_MANAGER_UID to uid 0 via sys_reboot.
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#define KSU_INSTALL_MAGIC1 0xDEADBEEF
#define KSU_INSTALL_MAGIC2 0xCAFEBABE
#define CHANGE_MANAGER_UID 10006
#define KSU_IOCTL_GET_MANAGER_APPID _IOC(_IOC_READ, 'K', 10, 0)

static int manager_appid(uint32_t *appid)
{
    int fd = -1;
    syscall(SYS_reboot, KSU_INSTALL_MAGIC1, KSU_INSTALL_MAGIC2, 0, &fd);
    if (fd < 0) {
        fprintf(stderr, "manager fd unavailable\n");
        return -1;
    }
    int rc = ioctl(fd, KSU_IOCTL_GET_MANAGER_APPID, appid);
    int saved_errno = errno;
    close(fd);
    if (rc != 0) {
        fprintf(stderr, "manager appid query failed: %d\n", saved_errno);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2 || geteuid() != 0) {
        fprintf(stderr, "usage: m08_manager_select get|<user-0-app-id> (uid 0 required)\n");
        return 2;
    }
    if (strcmp(argv[1], "get") == 0) {
        uint32_t current = 0;
        if (manager_appid(&current) != 0) return 1;
        printf("MANAGER_APPID=%" PRIu32 "\n", current);
        return 0;
    }
    char *end = NULL;
    errno = 0;
    unsigned long target = strtoul(argv[1], &end, 10);
    if (errno || !end || *end || target < 10000 || target > 19999) {
        fprintf(stderr, "invalid manager app ID\n");
        return 2;
    }
    uint32_t before = 0;
    if (manager_appid(&before) != 0) return 1;
    if (before != target) {
        uintptr_t reply = 0;
        syscall(SYS_reboot, KSU_INSTALL_MAGIC1, CHANGE_MANAGER_UID,
                (unsigned int)target, &reply);
        if (reply != (uintptr_t)&reply) {
            fprintf(stderr, "manager app ID switch not acknowledged\n");
            return 1;
        }
    }
    uint32_t after = 0;
    if (manager_appid(&after) != 0 || after != target) {
        fprintf(stderr, "manager app ID verification failed\n");
        return 1;
    }
    printf("MANAGER_APPID=%" PRIu32 " PREVIOUS=%" PRIu32 "\n", after, before);
    return 0;
}
