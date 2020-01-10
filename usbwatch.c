#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/IOMessage.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <ctype.h>

#define MAX_RULES 64
#define MAX_CMD_LEN 512
#define VERSION "1.0.1"

typedef struct {
    uint16_t vendor_id;
    uint16_t product_id;
    char on_connect[MAX_CMD_LEN];
    char on_disconnect[MAX_CMD_LEN];
} rule_t;

typedef struct {
    io_object_t notification;
    uint16_t vendor_id;
    uint16_t product_id;
    char name[256];
} device_t;

static rule_t rules[MAX_RULES];
static int rule_count = 0;
static IONotificationPortRef notify_port;
static io_iterator_t added_iter;
static volatile sig_atomic_t running = 1;
static int debug_mode = 0;
static int quiet_mode = 0;

static void log_event(const char* event, const char* device, uint16_t vid, uint16_t pid) {
    if (quiet_mode) return;
    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    printf("[%02d:%02d:%02d] %s: %s (vid=%04x pid=%04x)\n",
           t->tm_hour, t->tm_min, t->tm_sec, event, device, vid, pid);
    fflush(stdout);
}

static void debug_log(const char* fmt, ...) {
    if (!debug_mode) return;
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "[debug] ");
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);
}

static void signal_handler(int sig) {
    running = 0;
    CFRunLoopStop(CFRunLoopGetCurrent());
}

static uint16_t get_device_property(io_service_t device, CFStringRef key) {
    CFNumberRef num = IORegistryEntryCreateCFProperty(device, key, kCFAllocatorDefault, 0);
    uint16_t value = 0;
    if (num) {
        CFNumberGetValue(num, kCFNumberSInt16Type, &value);
        CFRelease(num);
    }
    return value;
}

static void get_device_name(io_service_t device, char* name, size_t len) {
    CFStringRef cf_name = IORegistryEntryCreateCFProperty(device, 
        CFSTR(kUSBProductString), kCFAllocatorDefault, 0);
    if (cf_name) {
        CFStringGetCString(cf_name, name, len, kCFStringEncodingUTF8);
        CFRelease(cf_name);
    } else {
        strncpy(name, "Unknown Device", len);
    }
}

static rule_t* find_rule(uint16_t vid, uint16_t pid) {
    for (int i = 0; i < rule_count; i++) {
        if ((rules[i].vendor_id == 0 || rules[i].vendor_id == vid) &&
            (rules[i].product_id == 0 || rules[i].product_id == pid)) {
            return &rules[i];
        }
    }
    return NULL;
}

static void expand_variables(const char* cmd, char* out, size_t len,
                             const char* device, uint16_t vid, uint16_t pid) {
    char vid_str[8], pid_str[8];
    snprintf(vid_str, sizeof(vid_str), "%04x", vid);
    snprintf(pid_str, sizeof(pid_str), "%04x", pid);
    
    const char* src = cmd;
    char* dst = out;
    char* end = out + len - 1;
    
    while (*src && dst < end) {
        if (strncmp(src, "${DEVICE}", 9) == 0) {
            size_t n = strlen(device);
            if (dst + n < end) {
                strcpy(dst, device);
                dst += n;
            }
            src += 9;
        } else if (strncmp(src, "${VID}", 6) == 0) {
            if (dst + 4 < end) {
                strcpy(dst, vid_str);
                dst += 4;
            }
            src += 6;
        } else if (strncmp(src, "${PID}", 6) == 0) {
            if (dst + 4 < end) {
                strcpy(dst, pid_str);
                dst += 4;
            }
            src += 6;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static void run_command(const char* cmd, const char* device, uint16_t vid, uint16_t pid) {
    char expanded[MAX_CMD_LEN];
    expand_variables(cmd, expanded, sizeof(expanded), device, vid, pid);
    debug_log("running: %s", expanded);
    system(expanded);
}

static void device_removed(void* refcon, io_service_t service,
                           natural_t type, void* arg) {
    device_t* dev = (device_t*)refcon;
    if (!dev) return;
    
    if (type == kIOMessageServiceIsTerminated) {
        log_event("disconnected", dev->name, dev->vendor_id, dev->product_id);
        
        rule_t* rule = find_rule(dev->vendor_id, dev->product_id);
        if (rule && rule->on_disconnect[0]) {
            run_command(rule->on_disconnect, dev->name, dev->vendor_id, dev->product_id);
        }
        
        IOObjectRelease(dev->notification);
        free(dev);
    }
}

static void device_added(void* refcon, io_iterator_t iterator) {
    io_service_t device;
    
    while ((device = IOIteratorNext(iterator))) {
        device_t* dev = calloc(1, sizeof(device_t));
        if (!dev) {
            IOObjectRelease(device);
            continue;
        }
        
        dev->vendor_id = get_device_property(device, CFSTR(kUSBVendorID));
        dev->product_id = get_device_property(device, CFSTR(kUSBProductID));
        get_device_name(device, dev->name, sizeof(dev->name));
        
        log_event("connected", dev->name, dev->vendor_id, dev->product_id);
        
        IOServiceAddInterestNotification(notify_port, device,
            kIOGeneralInterest, device_removed, dev, &dev->notification);
        
        rule_t* rule = find_rule(dev->vendor_id, dev->product_id);
        if (rule && rule->on_connect[0]) {
            run_command(rule->on_connect, dev->name, dev->vendor_id, dev->product_id);
        }
        
        IOObjectRelease(device);
    }
}

static char* skip_whitespace(char* s) {
    while (*s && isspace(*s)) s++;
    return s;
}

static void strip_line(char* line) {
    char* nl = strchr(line, '\n');
    if (nl) *nl = '\0';
    char* cr = strchr(line, '\r');
    if (cr) *cr = '\0';
}

static int parse_config(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "cannot open config: %s (%s)\n", path, strerror(errno));
        return -1;
    }
    
    char line[1024];
    rule_t* current = NULL;
    
    while (fgets(line, sizeof(line), f)) {
        strip_line(line);
        
        char* p = skip_whitespace(line);
        if (p[0] == '#' || p[0] == '\0') continue;
        
        if (p[0] == '[') {
            char* end = strchr(p, ']');
            if (!end) continue;
            *end = '\0';
            
            if (rule_count >= MAX_RULES) break;
            current = &rules[rule_count++];
            memset(current, 0, sizeof(rule_t));
            
            if (p[1] == '*') {
                current->vendor_id = 0;
                current->product_id = 0;
            } else {
                sscanf(p + 1, "%hx:%hx", &current->vendor_id, &current->product_id);
            }
        } else if (current) {
            if (strncmp(p, "on_connect=", 11) == 0) {
                strncpy(current->on_connect, p + 11, MAX_CMD_LEN - 1);
            } else if (strncmp(p, "on_disconnect=", 14) == 0) {
                strncpy(current->on_disconnect, p + 14, MAX_CMD_LEN - 1);
            }
        }
    }
    
    fclose(f);
    return 0;
}

static void list_devices(void) {
    CFMutableDictionaryRef match = IOServiceMatching(kIOUSBDeviceClassName);
    io_iterator_t iter;
    
    if (IOServiceGetMatchingServices(kIOMasterPortDefault, match, &iter) != KERN_SUCCESS) {
        fprintf(stderr, "failed to get usb devices\n");
        return;
    }
    
    io_service_t device;
    printf("connected usb devices:\n");
    
    while ((device = IOIteratorNext(iter))) {
        uint16_t vid = get_device_property(device, CFSTR(kUSBVendorID));
        uint16_t pid = get_device_property(device, CFSTR(kUSBProductID));
        char name[256];
        get_device_name(device, name, sizeof(name));
        
        printf("  %04x:%04x  %s\n", vid, pid, name);
        IOObjectRelease(device);
    }
    
    IOObjectRelease(iter);
}

static void print_usage(const char* prog) {
    printf("usage: %s [options]\n", prog);
    printf("options:\n");
    printf("  -l          list connected devices\n");
    printf("  -c <file>   config file path\n");
    printf("  -d          debug mode\n");
    printf("  -q          quiet mode (no event logging)\n");
    printf("  -v          show version\n");
    printf("  -h          show this help\n");
}

int main(int argc, char** argv) {
    int opt;
    const char* config_path = NULL;
    int list_mode = 0;
    
    while ((opt = getopt(argc, argv, "lc:dqvh")) != -1) {
        switch (opt) {
            case 'l':
                list_mode = 1;
                break;
            case 'c':
                config_path = optarg;
                break;
            case 'd':
                debug_mode = 1;
                break;
            case 'q':
                quiet_mode = 1;
                break;
            case 'v':
                printf("usbwatch %s\n", VERSION);
                return 0;
            case 'h':
            default:
                print_usage(argv[0]);
                return 0;
        }
    }
    
    if (list_mode) {
        list_devices();
        return 0;
    }
    
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    if (config_path) {
        if (parse_config(config_path) < 0) {
            return 1;
        }
        if (!quiet_mode) {
            printf("loaded %d rules from %s\n", rule_count, config_path);
        }
    }
    
    notify_port = IONotificationPortCreate(kIOMasterPortDefault);
    if (!notify_port) {
        fprintf(stderr, "failed to create notification port\n");
        return 1;
    }
    
    CFRunLoopSourceRef run_loop_source = IONotificationPortGetRunLoopSource(notify_port);
    CFRunLoopAddSource(CFRunLoopGetCurrent(), run_loop_source, kCFRunLoopDefaultMode);
    
    CFMutableDictionaryRef match = IOServiceMatching(kIOUSBDeviceClassName);
    kern_return_t kr = IOServiceAddMatchingNotification(notify_port,
        kIOFirstMatchNotification, match, device_added, NULL, &added_iter);
    
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "failed to register for notifications\n");
        return 1;
    }
    
    device_added(NULL, added_iter);
    
    if (!quiet_mode) {
        printf("usbwatch: watching for usb events... (ctrl-c to quit)\n");
    }
    
    CFRunLoopRun();
    
    IOObjectRelease(added_iter);
    IONotificationPortDestroy(notify_port);
    
    if (!quiet_mode) {
        printf("\nusbwatch: shutting down\n");
    }
    return 0;
}
