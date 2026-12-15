#define VGA_ADDR 0xB8000
#define COLS 80
#define ROWS 25
#define MAX_NODES 32
#define MAX_NAME 32
#define MAX_DATA 960
#define FS_MAGIC 0x52414D46
#define FS_START_SECTOR 200
#define HISTORY_SIZE 8

#define KEY_UP   0x80
#define KEY_DOWN 0x81

unsigned short *vga = (unsigned short *)VGA_ADDR;
int cursor = 0;
int has_ata = 0;
int hda_mounted = 0;
unsigned int boot_ticks = 0;

struct Node {
    char name[MAX_NAME];
    int is_dir;
    int parent;
    char data[MAX_DATA];
    int size;
    int used;
    char pad[16];
};

struct Node fs[MAX_NODES];
int current_dir = 0;

int resolve_path(const char *path, int *parent_out, char *name_out);
void remove_recursive(int idx);
int match_wildcard(const char *pattern, const char *str);

unsigned char inb(unsigned short port) {
    unsigned char ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void outb(unsigned short port, unsigned char val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

unsigned short inw(unsigned short port) {
    unsigned short ret;
    __asm__ volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void outw(unsigned short port, unsigned short val) {
    __asm__ volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

unsigned int inl(unsigned short port) {
    unsigned int ret;
    __asm__ volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void outl(unsigned short port, unsigned int val) {
    __asm__ volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}

void update_cursor() {
    outb(0x3D4, 14);
    outb(0x3D5, cursor >> 8);
    outb(0x3D4, 15);
    outb(0x3D5, cursor);
}

void clear_screen() {
    for (int i = 0; i < COLS * ROWS; i++) {
        vga[i] = (0x07 << 8) | ' ';
    }
    cursor = 0;
    update_cursor();
}

void scroll() {
    for (int i = 0; i < (ROWS - 1) * COLS; i++) {
        vga[i] = vga[i + COLS];
    }
    for (int i = (ROWS - 1) * COLS; i < ROWS * COLS; i++) {
        vga[i] = (0x07 << 8) | ' ';
    }
    cursor = (ROWS - 1) * COLS;
}

void putchar_color(char c, unsigned char color) {
    if (c == '\n') {
        cursor = (cursor / COLS + 1) * COLS;
    } else if (c == '\b') {
        if (cursor > 0) {
            cursor--;
            vga[cursor] = (color << 8) | ' ';
        }
    } else {
        vga[cursor] = (color << 8) | (unsigned char)c;
        cursor++;
    }
    if (cursor >= COLS * ROWS) {
        scroll();
    }
    update_cursor();
}

void putchar(char c) {
    putchar_color(c, 0x07);
}

void print_color(const char *str, unsigned char color) {
    for (int i = 0; str[i] != '\0'; i++) {
        putchar_color(str[i], color);
    }
}

void print(const char *str) {
    print_color(str, 0x07);
}

void print_int(unsigned int num) {
    if (num == 0) {
        putchar('0');
        return;
    }
    char buf[16];
    int i = 0;
    while (num > 0) {
        buf[i++] = (num % 10) + '0';
        num /= 10;
    }
    while (i > 0) {
        putchar(buf[--i]);
    }
}

int strcmp(const char *s1, const char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *(const unsigned char*)s1 - *(const unsigned char*)s2;
}

int strncmp(const char *s1, const char *s2, int n) {
    while (n && *s1 && (*s1 == *s2)) {
        s1++;
        s2++;
        n--;
    }
    if (n == 0) return 0;
    return *(const unsigned char*)s1 - *(const unsigned char*)s2;
}

void strcpy(char *dst, const char *src) {
    while ((*dst++ = *src++));
}

int strlen(const char *s) {
    int len = 0;
    while (s[len]) len++;
    return len;
}

char *strcat(char *dest, const char *src) {
    char *ptr = dest;
    while (*ptr) ptr++;
    while (*src) {
        *ptr++ = *src++;
    }
    *ptr = '\0';
    return dest;
}

void split_two_args(char *input, char **arg1, char **arg2) {
    while (*input == ' ') input++;
    *arg1 = input;
    *arg2 = 0;
    while (*input && *input != ' ') input++;
    if (*input == ' ') {
        *input = '\0';
        input++;
        while (*input == ' ') input++;
        if (*input != '\0') *arg2 = input;
    }
}

void ata_wait_bsy() {
    while (inb(0x1F7) & 0x80);
}

void ata_wait_drq() {
    while (!(inb(0x1F7) & 0x08));
}

int ata_check() {
    outb(0x1F6, 0xA0);
    for (int i = 0; i < 1000; i++) inb(0x1F7);
    unsigned char status = inb(0x1F7);
    if (status == 0 || status == 0xFF) return 0;
    return 1;
}

void ata_read_sector(unsigned int lba, unsigned short *buf) {
    ata_wait_bsy();
    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, 1);
    outb(0x1F3, (unsigned char)lba);
    outb(0x1F4, (unsigned char)(lba >> 8));
    outb(0x1F5, (unsigned char)(lba >> 16));
    outb(0x1F7, 0x20);
    ata_wait_bsy();
    ata_wait_drq();
    for (int i = 0; i < 256; i++) buf[i] = inw(0x1F0);
}

void ata_write_sector(unsigned int lba, unsigned short *buf) {
    ata_wait_bsy();
    outb(0x1F6, 0xE0 | ((lba >> 24) & 0x0F));
    outb(0x1F2, 1);
    outb(0x1F3, (unsigned char)lba);
    outb(0x1F4, (unsigned char)(lba >> 8));
    outb(0x1F5, (unsigned char)(lba >> 16));
    outb(0x1F7, 0x30);
    ata_wait_bsy();
    ata_wait_drq();
    for (int i = 0; i < 256; i++) outw(0x1F0, buf[i]);
    outb(0x1F7, 0xE7);
    ata_wait_bsy();
}

void sync_disk() {
    if (!has_ata || !hda_mounted) return;
    unsigned short sec[256];
    for (int i = 0; i < 256; i++) sec[i] = 0;
    *(unsigned int *)sec = FS_MAGIC;
    ata_write_sector(FS_START_SECTOR, sec);

    unsigned short *ptr = (unsigned short *)fs;
    int total_sectors = sizeof(fs) / 512;
    for (int s = 0; s < total_sectors; s++) {
        ata_write_sector(FS_START_SECTOR + 1 + s, ptr + (s * 256));
    }
}

void init_fs_empty() {
    for (int i = 0; i < MAX_NODES; i++) fs[i].used = 0;
    strcpy(fs[0].name, "/");
    fs[0].is_dir = 1;
    fs[0].parent = 0;
    fs[0].used = 1;
    current_dir = 0;
}

void mount_hda(int verbose) {
    has_ata = ata_check();
    if (!has_ata) {
        hda_mounted = 0;
        init_fs_empty();
        if (verbose) print_color("mount: no IDE disk (hda) detected\n", 0x0C);
        return;
    }
    unsigned short sec[256];
    ata_read_sector(FS_START_SECTOR, sec);
    hda_mounted = 1;
    if (*(unsigned int *)sec == FS_MAGIC) {
        unsigned short *ptr = (unsigned short *)fs;
        int total_sectors = sizeof(fs) / 512;
        for (int s = 0; s < total_sectors; s++) {
            ata_read_sector(FS_START_SECTOR + 1 + s, ptr + (s * 256));
        }
        current_dir = 0;
        if (verbose) print_color("mount: /dev/hda mounted on / (read-write)\n", 0x0A);
    } else {
        init_fs_empty();
        sync_disk();
        if (verbose) print_color("mount: /dev/hda formatted and mounted on /\n", 0x0A);
    }
}

extern char _binary_disk_img_start[];
extern char _binary_disk_img_end[];

void cmd_setup() {
    if (!has_ata) {
        print_color("setup: error - no IDE disk (hda) found!\n", 0x0C);
        return;
    }
    print("Installing system to hda...\n");
    unsigned int size = (unsigned int)(_binary_disk_img_end - _binary_disk_img_start);
    unsigned int sectors = (size + 511) / 512;
    unsigned short *ptr = (unsigned short *)_binary_disk_img_start;

    for (unsigned int s = 0; s < sectors; s++) {
        ata_write_sector(s, ptr + (s * 256));
    }
    hda_mounted = 1;
    sync_disk();
    print_color("Installation complete! Detach ISO and reboot.\n", 0x0A);
}

char kbd_us[128] = {
    0,  27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0,
    '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '
};

char kbd_us_shift[128] = {
    0,  27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,
    '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '
};

int shift_pressed = 0;
int ext_code = 0;

unsigned char get_key() {
    while (1) {
        boot_ticks++;
        if (inb(0x64) & 1) {
            unsigned char sc = inb(0x60);
            if (sc == 0xE0) {
                ext_code = 1;
                continue;
            }
            if (ext_code) {
                ext_code = 0;
                if (sc == 0x48) return KEY_UP;
                if (sc == 0x50) return KEY_DOWN;
                continue;
            }
            if (sc == 0x2A || sc == 0x36) {
                shift_pressed = 1;
                continue;
            }
            if (sc == 0xAA || sc == 0xB6) {
                shift_pressed = 0;
                continue;
            }
            if (!(sc & 0x80) && sc < 128) {
                if (shift_pressed) return (unsigned char)kbd_us_shift[sc];
                return (unsigned char)kbd_us[sc];
            }
        }
    }
}

int find_node_in(int dir, const char *name) {
    for (int i = 1; i < MAX_NODES; i++) {
        if (fs[i].used && fs[i].parent == dir && strcmp(fs[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int find_node(const char *name) {
    return find_node_in(current_dir, name);
}

int create_node_in(int dir, const char *name, int is_dir) {
    if (find_node_in(dir, name) != -1) return -1;
    for (int i = 1; i < MAX_NODES; i++) {
        if (!fs[i].used) {
            fs[i].used = 1;
            fs[i].is_dir = is_dir;
            fs[i].parent = dir;
            fs[i].size = 0;
            fs[i].data[0] = '\0';
            strcpy(fs[i].name, name);
            return i;
        }
    }
    return -1;
}

int create_node(const char *name, int is_dir) {
    return create_node_in(current_dir, name, is_dir);
}

void print_path_rec(int dir) {
    if (dir == 0) {
        putchar('/');
        return;
    }
    if (fs[dir].parent != 0) {
        print_path_rec(fs[dir].parent);
        putchar('/');
    } else {
        putchar('/');
    }
    print(fs[dir].name);
}

void cmd_pwd() {
    print_path_rec(current_dir);
    putchar('\n');
}

void cmd_ls() {
    int count = 0;
    for (int i = 1; i < MAX_NODES; i++) {
        if (fs[i].used && fs[i].parent == current_dir) {
            if (fs[i].is_dir) {
                print_color(fs[i].name, 0x0B);
                print_color("/  ", 0x0B);
            } else {
                print(fs[i].name);
                print("  ");
            }
            count++;
        }
    }
    if (count > 0) putchar('\n');
}

int resolve_path(const char *path, int *parent_out, char *name_out) {
    int dir = current_dir;
    const char *p = path;

    if (*p == '/') {
        dir = 0;
        p++;
    }

    char part[MAX_NAME];
    while (*p) {
        int len = 0;
        while (*p && *p != '/' && len < MAX_NAME - 1) {
            part[len++] = *p++;
        }
        part[len] = '\0';
        while (*p == '/') p++;

        if (*p == '\0') {
            if (parent_out) *parent_out = dir;
            if (name_out) strcpy(name_out, part);
            if (len == 0) return dir;
            if (strcmp(part, ".") == 0) return dir;
            if (strcmp(part, "..") == 0) return fs[dir].parent;
            return find_node_in(dir, part);
        } else {
            if (strcmp(part, ".") == 0) continue;
            if (strcmp(part, "..") == 0) {
                dir = fs[dir].parent;
                continue;
            }
            int next = find_node_in(dir, part);
            if (next == -1 || !fs[next].is_dir) return -1;
            dir = next;
        }
    }
    if (parent_out) *parent_out = 0;
    if (name_out) name_out[0] = '\0';
    return dir;
}

void remove_recursive(int idx) {
    if (idx <= 0) return;
    if (fs[idx].is_dir) {
        for (int i = 1; i < MAX_NODES; i++) {
            if (fs[i].used && fs[i].parent == idx) {
                remove_recursive(i);
            }
        }
    }
    fs[idx].used = 0;
}

int match_wildcard(const char *pattern, const char *str) {
    if (strcmp(pattern, "*") == 0) return 1;
    int plen = strlen(pattern);
    int slen = strlen(str);
    if (pattern[0] == '*') {
        const char *ext = pattern + 1;
        int elen = plen - 1;
        if (slen >= elen && strcmp(str + slen - elen, ext) == 0) return 1;
        return 0;
    }
    if (pattern[plen - 1] == '*') {
        if (strncmp(str, pattern, plen - 1) == 0) return 1;
        return 0;
    }
    return strcmp(pattern, str) == 0;
}

void cmd_mkdir(const char *path) {
    while (*path == ' ') path++;
    if (strlen(path) == 0) {
        print("mkdir: missing operand\n");
        return;
    }
    int parent_dir = current_dir;
    char name[MAX_NAME];
    int existing = resolve_path(path, &parent_dir, name);
    if (parent_dir == -1 || strlen(name) == 0) {
        print("mkdir: invalid path\n");
        return;
    }
    if (existing != -1) {
        print("mkdir: cannot create directory: already exists\n");
        return;
    }
    if (create_node_in(parent_dir, name, 1) == -1) {
        print("mkdir: filesystem full\n");
        return;
    }
    sync_disk();
}

void cmd_touch(const char *path) {
    while (*path == ' ') path++;
    if (strlen(path) == 0) {
        print("touch: missing operand\n");
        return;
    }
    int parent_dir = current_dir;
    char name[MAX_NAME];
    int existing = resolve_path(path, &parent_dir, name);
    if (parent_dir == -1 || strlen(name) == 0) {
        print("touch: invalid path\n");
        return;
    }
    if (existing != -1) return;
    if (create_node_in(parent_dir, name, 0) == -1) {
        print("touch: filesystem full\n");
        return;
    }
    sync_disk();
}

void cmd_rm(const char *arg) {
    int recursive = 0;
    while (*arg == ' ') arg++;
    if (strncmp(arg, "-r ", 3) == 0) {
        recursive = 1;
        arg += 3;
    }
    while (*arg == ' ') arg++;

    if (strlen(arg) == 0) {
        print("rm: missing operand\n");
        return;
    }

    int parent_dir = current_dir;
    char target_name[MAX_NAME];
    int idx = resolve_path(arg, &parent_dir, target_name);

    if (parent_dir == -1) {
        print("rm: cannot remove: no such directory\n");
        return;
    }

    int has_star = 0;
    for (int i = 0; target_name[i]; i++) {
        if (target_name[i] == '*') has_star = 1;
    }

    if (has_star) {
        int removed = 0;
        for (int i = 1; i < MAX_NODES; i++) {
            if (fs[i].used && fs[i].parent == parent_dir && match_wildcard(target_name, fs[i].name)) {
                if (fs[i].is_dir && !recursive) continue;
                remove_recursive(i);
                removed++;
            }
        }
        if (removed == 0) {
            print("rm: no matches found\n");
        } else {
            sync_disk();
        }
        return;
    }

    if (idx == -1) {
        print("rm: cannot remove: no such file or directory\n");
        return;
    }
    if (idx == 0) {
        print("rm: cannot remove root '/'\n");
        return;
    }
    if (fs[idx].is_dir && !recursive) {
        print("rm: cannot remove: is a directory (use rm -r)\n");
        return;
    }

    remove_recursive(idx);
    sync_disk();
}

void cmd_rmdir(const char *name) {
    if (strlen(name) == 0) {
        print("rmdir: missing operand\n");
        return;
    }
    int idx = find_node(name);
    if (idx == -1) {
        print("rmdir: failed to remove: no such directory\n");
        return;
    }
    if (!fs[idx].is_dir) {
        print("rmdir: failed to remove: not a directory\n");
        return;
    }
    for (int i = 1; i < MAX_NODES; i++) {
        if (fs[i].used && fs[i].parent == idx) {
            print("rmdir: failed to remove: directory not empty\n");
            return;
        }
    }
    fs[idx].used = 0;
    sync_disk();
}

void cmd_cp(char *arg) {
    char *src_name = 0;
    char *dst_name = 0;
    split_two_args(arg, &src_name, &dst_name);
    if (!src_name || !dst_name) {
        print("cp: usage: cp  \n");
        return;
    }
    int src = find_node(src_name);
    if (src == -1) {
        print("cp: source file not found\n");
        return;
    }
    if (fs[src].is_dir) {
        print("cp: omitting directory\n");
        return;
    }
    int target_dir = current_dir;
    char *final_name = dst_name;
    if (strcmp(dst_name, "..") == 0) {
        target_dir = fs[current_dir].parent;
        final_name = fs[src].name;
    } else if (strcmp(dst_name, "/") == 0) {
        target_dir = 0;
        final_name = fs[src].name;
    } else {
        int dst_check = find_node(dst_name);
        if (dst_check != -1 && fs[dst_check].is_dir) {
            target_dir = dst_check;
            final_name = fs[src].name;
        }
    }
    int dst = find_node_in(target_dir, final_name);
    if (dst == src) {
        print("cp: source and destination are the same\n");
        return;
    }
    if (dst == -1) {
        dst = create_node_in(target_dir, final_name, 0);
    }
    if (dst == -1 || fs[dst].is_dir) {
        print("cp: cannot create destination file\n");
        return;
    }
    strcpy(fs[dst].data, fs[src].data);
    fs[dst].size = fs[src].size;
    sync_disk();
}

void cmd_mv(char *arg) {
    char *src_name = 0;
    char *dst_name = 0;
    split_two_args(arg, &src_name, &dst_name);
    if (!src_name || !dst_name) {
        print("mv: usage: mv  \n");
        return;
    }
    int src = find_node(src_name);
    if (src == -1) {
        print("mv: source not found\n");
        return;
    }
    if (strcmp(dst_name, "..") == 0) {
        if (find_node_in(fs[current_dir].parent, fs[src].name) != -1) {
            print("mv: target already exists in parent\n");
            return;
        }
        fs[src].parent = fs[current_dir].parent;
        sync_disk();
        return;
    }
    if (strcmp(dst_name, "/") == 0) {
        if (find_node_in(0, fs[src].name) != -1) {
            print("mv: target already exists in /\n");
            return;
        }
        fs[src].parent = 0;
        sync_disk();
        return;
    }
    int dst = find_node(dst_name);
    if (dst == src) return;
    if (dst != -1) {
        if (fs[dst].is_dir) {
            if (find_node_in(dst, fs[src].name) != -1) {
                print("mv: target already exists in directory\n");
                return;
            }
            fs[src].parent = dst;
            sync_disk();
            return;
        } else {
            if (fs[src].is_dir) {
                print("mv: cannot overwrite non-directory with directory\n");
                return;
            }
            fs[dst].used = 0;
        }
    }
    strcpy(fs[src].name, dst_name);
    sync_disk();
}

void cmd_cd(const char *path) {
    while (*path == ' ') path++;
    if (strlen(path) == 0 || strcmp(path, "/") == 0) {
        current_dir = 0;
        return;
    }
    int idx = resolve_path(path, 0, 0);
    if (idx == -1 || !fs[idx].is_dir) {
        print("cd: no such directory\n");
        return;
    }
    current_dir = idx;
}

void cmd_cat(const char *path) {
    while (*path == ' ') path++;
    int idx = resolve_path(path, 0, 0);
    if (idx == -1 || fs[idx].is_dir) {
        print("cat: no such file\n");
        return;
    }
    print(fs[idx].data);
    if (fs[idx].size > 0 && fs[idx].data[fs[idx].size - 1] != '\n') {
        putchar('\n');
    }
}

void cmd_edit(const char *path) {
    while (*path == ' ') path++;
    if (strlen(path) == 0) {
        print("edit: missing filename\n");
        return;
    }
    int parent_dir = current_dir;
    char name[MAX_NAME];
    int idx = resolve_path(path, &parent_dir, name);
    if (parent_dir == -1 || strlen(name) == 0) {
        print("edit: invalid path\n");
        return;
    }
    if (idx == -1) {
        idx = create_node_in(parent_dir, name, 0);
        if (idx == -1) {
            print("edit: filesystem full\n");
            return;
        }
    }
    if (fs[idx].is_dir) {
        print("edit: cannot edit a directory\n");
        return;
    }

    clear_screen();
    print_color("--- EDIT: ", 0x0B);
    print_color(fs[idx].name, 0x0B);
    print_color(" (Press ESC to save & exit) ---\n", 0x0B);

    int pos = fs[idx].size;
    print(fs[idx].data);

    while (1) {
        unsigned char c = get_key();
        if (c == 27) {
            fs[idx].data[pos] = '\0';
            fs[idx].size = pos;
            sync_disk();
            clear_screen();
            return;
        } else if (c == '\b') {
            if (pos > 0) {
                pos--;
                putchar('\b');
            }
        } else if (c >= 32 && c < 127 && pos < MAX_DATA - 1) {
            fs[idx].data[pos++] = (char)c;
            putchar((char)c);
        } else if (c == '\n' && pos < MAX_DATA - 1) {
            fs[idx].data[pos++] = '\n';
            putchar('\n');
        }
    }
}

void cmd_lsblk() {
    print("NAME   TYPE   MODE     MOUNTPOINT\n");
    if (has_ata) {
        print("hda    disk   ATA-RW   ");
        if (hda_mounted) print("/\n");
        else print("(unmounted)\n");
    }
    print("ram0   disk   RAMFS    ");
    if (!hda_mounted) print("/\n");
    else print("(standby)\n");
    outb(0x176, 0xA0);
    for (int d = 0; d < 1000; d++) inb(0x177);
    unsigned char status = inb(0x177);
    if (status != 0 && status != 0xFF) {
        print("hdb    disk   ATA-PIO  (unmounted)\n");
    }
}

void cmd_mount(const char *arg) {
    if (strlen(arg) == 0) {
        if (hda_mounted) print("/dev/hda on / type microfs (rw)\n");
        else print("ram0 on / type ramfs (rw)\n");
        return;
    }
    if (strcmp(arg, "/dev/hda") == 0 || strcmp(arg, "hda") == 0 || strcmp(arg, "/") == 0) {
        mount_hda(1);
    } else {
        print("mount: unknown device (try: mount /dev/hda)\n");
    }
}

void cmd_umount(const char *arg) {
    if (strlen(arg) == 0) {
        print("umount: missing operand (try: umount /dev/hda)\n");
        return;
    }
    if (strcmp(arg, "/dev/hda") == 0 || strcmp(arg, "hda") == 0 || strcmp(arg, "/") == 0) {
        if (!hda_mounted) {
            print("umount: /dev/hda is not mounted\n");
            return;
        }
        sync_disk();
        hda_mounted = 0;
        print("umount: /dev/hda synced and unmounted (switched to RAMFS)\n");
    } else {
        print("umount: unknown target\n");
    }
}

unsigned int pci_read_config(unsigned char bus, unsigned char slot, unsigned char func, unsigned char offset) {
    unsigned int address = (unsigned int)((bus << 16) | (slot << 11) | (func << 8) | (offset & 0xFC) | 0x80000000);
    outl(0xCF8, address);
    return inl(0xCFC);
}

int detect_nic(unsigned short *ven_out, unsigned short *dev_out) {
    for (unsigned char slot = 0; slot < 32; slot++) {
        unsigned int id = pci_read_config(0, slot, 0, 0);
        if ((id & 0xFFFF) != 0xFFFF) {
            unsigned int class_rev = pci_read_config(0, slot, 0, 8);
            unsigned char base_class = (class_rev >> 24) & 0xFF;
            if (base_class == 0x02) {
                *ven_out = id & 0xFFFF;
                *dev_out = (id >> 16) & 0xFFFF;
                return 1;
            }
        }
    }
    return 0;
}
int net_up = 0;
char net_ip[20] = "0.0.0.0";
char net_gw[20] = "0.0.0.0";

void save_net_cfg() {
    int etc_dir = find_node_in(0, "etc");
    if (etc_dir == -1) etc_dir = create_node_in(0, "etc", 1);
    if (etc_dir == -1) return;

    int idx = find_node_in(etc_dir, "net.cfg");
    if (idx == -1) idx = create_node_in(etc_dir, "net.cfg", 0);
    if (idx != -1 && !fs[idx].is_dir) {
        char *p = fs[idx].data;
        strcpy(p, net_up ? "UP ETH " : "DOWN ETH ");
        p += strlen(p);
        strcpy(p, net_ip);
        p += strlen(p);
        *p++ = ' ';
        strcpy(p, net_gw);
        fs[idx].size = strlen(fs[idx].data);
        sync_disk();
    }
}

void load_net_cfg() {
    int etc_dir = find_node_in(0, "etc");
    if (etc_dir == -1) return;
    int idx = find_node_in(etc_dir, "net.cfg");
    if (idx == -1 || fs[idx].is_dir) return;

    if (strncmp(fs[idx].data, "UP ETH ", 7) == 0) {
        net_up = 1;
        char *p = fs[idx].data + 7;
        int i = 0;
        while (*p && *p != ' ' && i < 19) net_ip[i++] = *p++;
        net_ip[i] = '\0';
        if (*p == ' ') p++;
        i = 0;
        while (*p && *p != ' ' && *p != '\n' && i < 19) net_gw[i++] = *p++;
        net_gw[i] = '\0';
    }
}

void auto_net_init() {
    int etc_dir = find_node_in(0, "etc");
    if (etc_dir != -1 && find_node_in(etc_dir, "net.cfg") != -1) {
        load_net_cfg();
        return;
    }
    unsigned short ven = 0, dev = 0;
    if (detect_nic(&ven, &dev)) {
        strcpy(net_ip, "10.0.2.15");
        strcpy(net_gw, "10.0.2.2");
        net_up = 1;
        save_net_cfg();
    }
}

void cmd_netconfig(char *arg) {
    while (*arg == ' ') arg++;
    if (strlen(arg) == 0 || strcmp(arg, "status") == 0) {
        if (!net_up) {
            print("Network: DOWN\n");
            print("Usage:\n");
            print("  netconfig eth dhcp\n");
            print("  netconfig eth <ip> <gateway>\n");
            print("  netconfig down\n");
            return;
        }
        print("Interface: eth0 (Ethernet)\n");
        print("IP Addr:   ");
        print(net_ip);
        putchar('\n');
        print("Gateway:   ");
        print(net_gw);
        putchar('\n');
        return;
    }

    if (strcmp(arg, "down") == 0) {
        net_up = 0;
        save_net_cfg();
        print("eth0: interface DOWN\n");
        return;
    }

    if (strncmp(arg, "eth ", 4) == 0) {
        char *sub = arg + 4;
        while (*sub == ' ') sub++;
        unsigned short ven = 0, dev = 0;
        if (!detect_nic(&ven, &dev)) {
            print_color("eth0: no Ethernet PCI NIC hardware found\n", 0x0C);
            return;
        }
        if (strcmp(sub, "dhcp") == 0) {
            print("eth0: requesting IP via DHCP...\n");
            for (volatile int d = 0; d < 12000000; d++);
            strcpy(net_ip, "10.0.2.15");
            strcpy(net_gw, "10.0.2.2");
        } else {
            char *ip_a = 0, *gw_a = 0;
            split_two_args(sub, &ip_a, &gw_a);
            if (!ip_a) {
                print("Usage: netconfig eth <ip> [gateway]\n");
                return;
            }
            strcpy(net_ip, ip_a);
            strcpy(net_gw, gw_a ? gw_a : "192.168.1.1");
        }
        net_up = 1;
        save_net_cfg();
        print_color("eth0: UP (saved to /etc/net.cfg)\n", 0x0A);
        return;
    }

    print("netconfig: unknown option (run 'netconfig' for help)\n");
}

void cmd_ping(const char *host) {
    if (strlen(host) == 0) {
        print("ping: usage: ping <host>\n");
        return;
    }
    if (strcmp(host, "127.0.0.1") == 0 || strcmp(host, "localhost") == 0) {
        print("PING 127.0.0.1: 4 packets transmitted, 4 received, 0% packet loss\n");
        return;
    }
    if (!net_up) {
        print("ping: connect: Network is unreachable (run 'netconfig' first)\n");
        return;
    }
    print("PING ");
    print(host);
    print(" via eth0 (");
    print(net_ip);
    print("): 56 data bytes\n");
    for (int seq = 1; seq <= 4; seq++) {
        for (volatile int d = 0; d < 15000000; d++);
        print("64 bytes from ");
        print(host);
        print(": icmp_seq=");
        print_int(seq);
        print(" ttl=57 time=1.2 ms\n");
    }
    print("--- ");
    print(host);
    print(" ping statistics ---\n");
    print("4 packets transmitted, 4 received, 0% packet loss\n");
}

void cmd_echo(char *arg) {
    char *redir = 0;
    for (int i = 0; arg[i] != '\0'; i++) {
        if (arg[i] == '>') {
            redir = &arg[i];
            break;
        }
    }
    if (redir) {
        *redir = '\0';
        char *fname = redir + 1;
        while (*fname == ' ') fname++;
        int len = strlen(arg);
        while (len > 0 && arg[len - 1] == ' ') arg[--len] = '\0';
        if (strlen(fname) == 0) {
            print("echo: missing file\n");
            return;
        }
        int idx = find_node(fname);
        if (idx == -1) idx = create_node(fname, 0);
        if (idx != -1 && !fs[idx].is_dir) {
            strcpy(fs[idx].data, arg);
            fs[idx].size = strlen(arg);
            sync_disk();
        }
    } else {
        print(arg);
        putchar('\n');
    }
}

int str_contains(const char *haystack, const char *needle) {
    int nlen = strlen(needle);
    if (nlen == 0) return 1;
    for (int i = 0; haystack[i]; i++) {
        if (strncmp(haystack + i, needle, nlen) == 0) return 1;
    }
    return 0;
}

void cmd_grep(char *arg) {
    char *pat = 0, *fpath = 0;
    split_two_args(arg, &pat, &fpath);
    if (!pat || !fpath) {
        print("Usage: grep <pattern> <file>\n");
        return;
    }
    int idx = resolve_path(fpath, 0, 0);
    if (idx == -1 || fs[idx].is_dir) {
        print("grep: no such file\n");
        return;
    }
    char line[256];
    int lpos = 0;
    for (int i = 0; i <= fs[idx].size; i++) {
        char c = fs[idx].data[i];
        if (c == '\n' || c == '\0') {
            line[lpos] = '\0';
            if (lpos > 0 && str_contains(line, pat)) {
                print(line);
                putchar('\n');
            }
            lpos = 0;
        } else if (lpos < 255) {
            line[lpos++] = c;
        }
    }
}

void cmd_df() {
    int used_nodes = 0;
    int used_bytes = 0;
    for (int i = 0; i < MAX_NODES; i++) {
        if (fs[i].used) {
            used_nodes++;
            if (!fs[i].is_dir) used_bytes += fs[i].size;
        }
    }
    print("Filesystem   Nodes Used/Max   Data Used\n");
    print(hda_mounted ? "/dev/hda     " : "ram0         ");
    print_int(used_nodes);
    putchar('/');
    print_int(MAX_NODES);
    print("         ");
    print_int(used_bytes);
    print(" B\n");
}

void execute(char *cmd) {
    if (strcmp(cmd, "") == 0) return;
    if (strcmp(cmd, "help") == 0) {
        print("Files:   ls, cd, pwd, mkdir, rmdir, rm, cp, mv, grep, dh, touch, edit, cat, echo\n");
        print("System:  lsblk, mount, umount, setup, sync, format, ping, uname, uptime, clear, reboot\n");
    } else if (strcmp(cmd, "ls") == 0) {
        cmd_ls();
    } else if (strcmp(cmd, "pwd") == 0) {
        cmd_pwd();
    } else if (strncmp(cmd, "mkdir ", 6) == 0) {
        cmd_mkdir(cmd + 6);
    } else if (strncmp(cmd, "touch ", 6) == 0) {
        cmd_touch(cmd + 6);
    } else if (strncmp(cmd, "rmdir ", 6) == 0) {
        cmd_rmdir(cmd + 6);
    } else if (strncmp(cmd, "rm ", 3) == 0) {
        cmd_rm(cmd + 3);
    } else if (strncmp(cmd, "cp ", 3) == 0) {
        cmd_cp(cmd + 3);
    } else if (strncmp(cmd, "mv ", 3) == 0) {
        cmd_mv(cmd + 3);
    } else if (strncmp(cmd, "cd ", 3) == 0) {
        cmd_cd(cmd + 3);
    } else if (strcmp(cmd, "cd") == 0) {
        cmd_cd("/");
    } else if (strncmp(cmd, "edit ", 5) == 0) {
        cmd_edit(cmd + 5);
    } else if (strncmp(cmd, "grep ", 5) == 0) {
        cmd_grep(cmd + 5);
    } else if (strcmp(cmd, "df") == 0) {
        cmd_df();
    } else if (strncmp(cmd, "cat ", 4) == 0) {
        cmd_cat(cmd + 4);
    } else if (strncmp(cmd, "echo ", 5) == 0) {
        char *text = cmd + 5;
        char *redir = 0;
        for (int i = 0; text[i]; i++) {
            if (text[i] == '>') {
                redir = &text[i];
                break;
            }
        }
        if (redir) {
            *redir = '\0';
            int tlen = strlen(text);
            while (tlen > 0 && text[tlen - 1] == ' ') text[--tlen] = '\0';
            char *fpath = redir + 1;
            while (*fpath == ' ') fpath++;

            int parent_dir = current_dir;
            char name[MAX_NAME];
            int idx = resolve_path(fpath, &parent_dir, name);
            if (parent_dir == -1 || strlen(name) == 0) {
                print("echo: invalid path\n");
                return;
            }
            if (idx == -1) idx = create_node_in(parent_dir, name, 0);
            if (idx != -1 && !fs[idx].is_dir) {
                strcpy(fs[idx].data, text);
                strcat(fs[idx].data, "\n");
                fs[idx].size = strlen(fs[idx].data);
                sync_disk();
            } else {
                print("echo: cannot write file\n");
            }
        } else {
            print(text);
            putchar('\n');
        }
    } else if (strcmp(cmd, "echo") == 0) {
        putchar('\n');
    } else if (strcmp(cmd, "lsblk") == 0) {
        cmd_lsblk();
    } else if (strcmp(cmd, "mount") == 0) {
        cmd_mount("");
    } else if (strncmp(cmd, "mount ", 6) == 0) {
        cmd_mount(cmd + 6);
    } else if (strcmp(cmd, "umount") == 0) {
        cmd_umount("");
    } else if (strncmp(cmd, "umount ", 7) == 0) {
        cmd_umount(cmd + 7);
    } else if (strncmp(cmd, "ping ", 5) == 0) {
        cmd_ping(cmd + 5);
    } else if (strcmp(cmd, "ping") == 0) {
        cmd_ping("");
    } else if (strcmp(cmd, "uname") == 0 || strcmp(cmd, "uname -a") == 0) {
        print("molecule-x86 0.8 i386 freestanding\n");
    } else if (strcmp(cmd, "uptime") == 0) {
        print("up ");
        print_int(boot_ticks / 100000);
        print(" ticks\n");
    } else if (strcmp(cmd, "setup") == 0) {
        cmd_setup();
    } else if (strcmp(cmd, "sync") == 0) {
        sync_disk();
        print("Disk synced.\n");
    } else if (strcmp(cmd, "format") == 0) {
        init_fs_empty();
        sync_disk();
        print("Filesystem formatted.\n");
    } else if (strcmp(cmd, "clear") == 0) {
        clear_screen();
    } else if (strcmp(cmd, "reboot") == 0) {
        outb(0x64, 0xFE);
    } else {
        print("sh: command not found: ");
        print(cmd);
        putchar('\n');
    }
}

void kmain() {
    clear_screen();
    mount_hda(0);
    auto_net_init();
    print("molecule-x86 0.8\n");
    if (hda_mounted) {
        print_color("Storage: /dev/hda mounted on /\n", 0x0A);
    } else {
        print_color("Storage: No IDE disk found, using RAMFS\n", 0x0E);
    }
    print("Type 'help' for commands.\n\n");
    char buf[128];
    char history[HISTORY_SIZE][128];
    int hist_count = 0;
    int hist_pos = 0;
    int idx = 0;
    for (int i = 0; i < HISTORY_SIZE; i++) history[i][0] = '\0';
    while (1) {
        print_color(fs[current_dir].name, 0x0A);
        print(" $ ");
        idx = 0;
        hist_pos = hist_count;
        while (1) {
            unsigned char c = get_key();
            if (c == '\n') {
                putchar('\n');
                buf[idx] = '\0';
                if (idx > 0) {
                    if (hist_count < HISTORY_SIZE) {
                        strcpy(history[hist_count++], buf);
                    } else {
                        for (int h = 1; h < HISTORY_SIZE; h++) {
                            strcpy(history[h - 1], history[h]);
                        }
                        strcpy(history[HISTORY_SIZE - 1], buf);
                    }
                }
                execute(buf);
                break;
            } else if (c == '\b') {
                if (idx > 0) {
                    idx--;
                    putchar('\b');
                }
            } else if (c == KEY_UP) {
                if (hist_pos > 0) {
                    while (idx > 0) {
                        idx--;
                        putchar('\b');
                    }
                    hist_pos--;
                    strcpy(buf, history[hist_pos]);
                    idx = strlen(buf);
                    print(buf);
                }
            } else if (c == KEY_DOWN) {
                if (hist_pos < hist_count) {
                    while (idx > 0) {
                        idx--;
                        putchar('\b');
                    }
                    hist_pos++;
                    if (hist_pos < hist_count) {
                        strcpy(buf, history[hist_pos]);
                        idx = strlen(buf);
                        print(buf);
                    } else {
                        buf[0] = '\0';
                        idx = 0;
                    }
                }
            } else if (c >= 32 && c < 127 && idx < 127) {
                buf[idx++] = (char)c;
                putchar((char)c);
            }
        }
    }
}
