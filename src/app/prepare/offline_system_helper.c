/* Preparation-only helper. Never use on a mounted or shared image.
 *
 * Applies a declarative manifest to one ext4 filesystem inside a raw image: it grows the
 * filesystem, creates or updates directories, writes regular files and removes paths, and sets the
 * mode, owner and SELinux label of each entry. Blocks are freed only when no other inode refers
 * to them, so an image with the shared_blocks feature (deduplicated blocks) stays consistent.
 *
 * Usage: offline-system IMAGE IMAGE_SHA256 OFFSET EXTENT MANIFEST MANIFEST_SHA256
 *
 * The manifest is LF-separated text with TAB-separated fields:
 *   voyemu-offline-system 1
 *   grow   BLOCKS
 *   dir    PATH MODE UID GID LABEL
 *   file   PATH MODE UID GID LABEL SHA256 SOURCE
 *   remove PATH
 * PATH is a normalized absolute path inside the filesystem, MODE four octal digits, LABEL an
 * SELinux context and SOURCE an absolute host path. grow comes first and at most once; the parent
 * of every path must exist when its entry applies. */
#include "../os/e2fs_helper_file.h"
#include "config.h"
#include "e2fs_helper_sha256.h"
#include "resize2fs.h"
#include <errno.h>
#include <ext2fs/ext2fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MANIFEST_LIMIT (4U << 20)
#define ENTRY_LIMIT 65536U
#define SOURCE_LIMIT (1ULL << 30)
#define PATH_LIMIT 4096U
#define LABEL_LIMIT 255U
/* The timestamp of new and rewritten inodes, as in Android build images: 2009-01-01. */
#define FIXED_TIME 1230768000

enum kind {
    GROW,
    DIR_ENTRY,
    FILE_ENTRY,
    REMOVE
};
struct entry {
    enum kind kind;
    char *path, *label, *sha, *source;
    unsigned mode, uid, gid;
    unsigned long long blocks, bytes;
};

/* resize2fs.c reports its phases through these; the helper does not track resources. */
char *program_name = "offline-system";

void init_resource_track(struct resource_track *track, const char *desc, io_channel channel) {
    (void)track;
    (void)desc;
    (void)channel;
}

void print_resource_track(ext2_resize_t rfs, struct resource_track *track, io_channel channel) {
    (void)rfs;
    (void)track;
    (void)channel;
}

static _Noreturn void fail(const char *message) {
    fprintf(stderr, "OFFLINE_SYSTEM: %s\n", message);
    exit(1);
}

static void check(errcode_t e, const char *message) {
    if (e) {
        fprintf(stderr, "OFFLINE_SYSTEM: %s: %s\n", message, error_message(e));
        exit(1);
    }
}

static void hex(Sha256 *ctx, char out[65]) {
    unsigned char digest[32];
    static const char digits[] = "0123456789abcdef";

    sha256_final(ctx, digest);

    for (unsigned i = 0; i < sizeof digest; i++) {
        out[2 * i] = digits[digest[i] >> 4];
        out[2 * i + 1] = digits[digest[i] & 15];
    }

    out[64] = 0;
}

static int valid_hash(const char *s) {
    if (strlen(s) != 64) {
        return 0;
    }

    for (; *s; s++) {
        if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f'))) {
            return 0;
        }
    }

    return 1;
}

/* A decimal without sign or leading zero, at most limit. */
static int decimal(const char *s, unsigned long long limit, unsigned long long *out) {
    if (!*s || (s[0] == '0' && s[1]) || strlen(s) > 20) {
        return 0;
    }

    unsigned long long v = 0;

    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9' || v > (limit - (unsigned)(*p - '0')) / 10) {
            return 0;
        }

        v = v * 10 + (unsigned)(*p - '0');
    }

    *out = v;

    return 1;
}

static int valid_mode(const char *s, unsigned *out) {
    if (strlen(s) != 4 || s[0] != '0') {
        return 0;
    }

    unsigned v = 0;

    for (unsigned i = 1; i < 4; i++) {
        if (s[i] < '0' || s[i] > '7') {
            return 0;
        }

        v = v * 8 + (unsigned)(s[i] - '0');
    }

    *out = v;

    return 1;
}

/* An absolute path without empty, . or .. components, control bytes or a trailing slash. */
static int valid_path(const char *s) {
    size_t n = strlen(s);

    if (n < 2 || n > PATH_LIMIT || s[0] != '/' || s[n - 1] == '/') {
        return 0;
    }

    for (const char *p = s; *p; p++) {
        if ((unsigned char)*p < 0x20 || *p == 0x7f) {
            return 0;
        }
    }

    for (const char *p = s + 1; *p;) {
        const char *slash = strchr(p, '/');
        size_t len = slash ? (size_t)(slash - p) : strlen(p);

        if (!len || len > 255 || (len == 1 && p[0] == '.') ||
            (len == 2 && p[0] == '.' && p[1] == '.')) {
            return 0;
        }

        p += len + (slash ? 1 : 0);
    }

    return 1;
}

static int valid_label(const char *s) {
    size_t n = strlen(s);

    if (n < 12 || n > LABEL_LIMIT || strncmp(s, "u:object_r:", 11)) {
        return 0;
    }

    for (const char *p = s; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '_' || *p == ':' || *p == '.' || *p == ',')) {
            return 0;
        }
    }

    return 1;
}

static void readat(HelperFile *fd, uint64_t pos, void *buf, size_t len) {
    if (!helper_read(fd, pos, buf, len)) {
        fail("short read");
    }
}

/* Hashes the whole image and, separately, the bytes outside [offset, offset + extent). */
static void image_hashes(HelperFile *fd, uint64_t size, uint64_t offset, uint64_t extent,
                         char whole[65], char outside[65]) {
    static unsigned char buf[1 << 20];
    Sha256 all, out;

    sha256_init(&all);
    sha256_init(&out);

    for (uint64_t at = 0; at < size;) {
        uint64_t end = at < offset ? offset : at < offset + extent ? offset + extent : size;
        size_t n = end - at < sizeof buf ? (size_t)(end - at) : sizeof buf;
        readat(fd, at, buf, n);

        if (whole) {
            sha256_update(&all, buf, n);
        }

        if (at < offset || at >= offset + extent) {
            sha256_update(&out, buf, n);
        }

        at += n;
    }

    if (whole) {
        hex(&all, whole);
    }

    hex(&out, outside);
}

static char *read_manifest(const char *path, const char *pin, size_t *len) {
    HelperIdentity id;
    HelperFile file;

    if (!helper_absolute(path) || !helper_open(path, NULL, &file, &id) ||
        id.size > MANIFEST_LIMIT || !id.size) {
        fail("unaliased bounded manifest required");
    }

    char *text = malloc((size_t)id.size + 1);

    if (!text) {
        fail("allocation");
    }

    readat(&file, 0, text, (size_t)id.size);
    helper_close(&file);
    text[id.size] = 0;
    Sha256 ctx;
    char out[65];
    sha256_init(&ctx);
    sha256_update(&ctx, (const unsigned char *)text, (size_t)id.size);
    hex(&ctx, out);

    if (strcmp(out, pin)) {
        fail("manifest hash mismatch");
    }

    *len = (size_t)id.size;

    return text;
}

/* Splits text in place into entries; every field is validated before any write. */
static struct entry *parse(char *text, size_t len, size_t *count) {
    if (text[len - 1] != '\n' || strlen(text) != len) {
        fail("manifest must be LF-terminated text");
    }

    struct entry *entries = calloc(ENTRY_LIMIT, sizeof *entries);
    size_t n = 0;
    unsigned line_no = 0;

    if (!entries) {
        fail("allocation");
    }

    for (char *line = text; *line;) {
        char *end = strchr(line, '\n');
        *end = 0;
        char *field[9];
        unsigned fields = 0;

        for (char *p = line;; p++) {
            if (fields == 9) {
                fail("manifest line has too many fields");
            }

            field[fields++] = p;
            p = strchr(p, '\t');

            if (!p) {
                break;
            }

            *p = 0;
        }

        if (line_no++ == 0) {
            if (fields != 2 || strcmp(field[0], "voyemu-offline-system") || strcmp(field[1], "1")) {
                fail("manifest header voyemu-offline-system 1 required");
            }

            line = end + 1;
            continue;
        }

        if (n == ENTRY_LIMIT) {
            fail("manifest entry bound");
        }

        struct entry *e = &entries[n];
        unsigned long long uid = 0, gid = 0;

        if (!strcmp(field[0], "grow") && fields == 2) {
            e->kind = GROW;

            if (n || !decimal(field[1], 1ULL << 32, &e->blocks) || !e->blocks) {
                fail("grow must be the first entry with a block count");
            }
        } else if (!strcmp(field[0], "dir") && fields == 6) {
            e->kind = DIR_ENTRY;
        } else if (!strcmp(field[0], "file") && fields == 8) {
            e->kind = FILE_ENTRY;

            if (!valid_hash(field[6]) || !helper_absolute(field[7])) {
                fail("file entry needs a SHA-256 and an absolute source");
            }

            e->sha = field[6];
            e->source = field[7];
        } else if (!strcmp(field[0], "remove") && fields == 2) {
            e->kind = REMOVE;
        } else {
            fail("unknown manifest entry");
        }

        if (e->kind != GROW) {
            if (!valid_path(field[1])) {
                fail("normalized absolute path required");
            }

            e->path = field[1];
        }

        if (e->kind == DIR_ENTRY || e->kind == FILE_ENTRY) {
            if (!valid_mode(field[2], &e->mode) || !decimal(field[3], 65535, &uid) ||
                !decimal(field[4], 65535, &gid) || !valid_label(field[5])) {
                fail("mode, owner or label invalid");
            }

            e->uid = (unsigned)uid;
            e->gid = (unsigned)gid;
            e->label = field[5];
        }

        for (size_t i = 0; e->path && i < n; i++) {
            if (entries[i].path && !strcmp(entries[i].path, e->path)) {
                fail("duplicate manifest path");
            }
        }

        n++;
        line = end + 1;
    }

    *count = n;

    return entries;
}

/* Streams a source, returning its size, and fails unless its bytes match the pin. When file is
 * given, the bytes are also written there; the hash covers exactly the bytes written. */
static unsigned long long copy_source(const struct entry *e, ext2_file_t file) {
    static unsigned char buf[1 << 16];
    HelperIdentity id;
    HelperFile in;
    Sha256 ctx;
    char out[65];

    if (!helper_open(e->source, NULL, &in, &id) || id.size > SOURCE_LIMIT) {
        fail("unaliased bounded source file required");
    }

    sha256_init(&ctx);

    for (uint64_t at = 0; at < id.size;) {
        size_t n = id.size - at < sizeof buf ? (size_t)(id.size - at) : sizeof buf;
        readat(&in, at, buf, n);
        sha256_update(&ctx, buf, n);

        if (file) {
            unsigned written = 0;
            check(ext2fs_file_write(file, buf, (unsigned)n, &written), "file write");

            if (written != n) {
                fail("short file write");
            }
        }

        at += n;
    }

    helper_close(&in);
    hex(&ctx, out);

    if (strcmp(out, e->sha)) {
        fail("source hash mismatch");
    }

    return id.size;
}

/* Resolves path without following symbolic links; returns 0 when the last component is absent
 * and fails when a parent is missing or not a directory. parent receives the directory. */
static ext2_ino_t resolve(ext2_filsys fs, const char *path, ext2_ino_t *parent, const char **name) {
    ext2_ino_t cur = EXT2_ROOT_INO;

    for (const char *p = path + 1;;) {
        const char *slash = strchr(p, '/');
        int len = slash ? (int)(slash - p) : (int)strlen(p);
        struct ext2_inode dir;
        ext2_ino_t next = 0;

        check(ext2fs_read_inode(fs, cur, &dir), "parent inode read");

        if (!LINUX_S_ISDIR(dir.i_mode)) {
            fail("path parent is not a directory");
        }

        errcode_t e = ext2fs_lookup(fs, cur, p, len, NULL, &next);

        if (!slash) {
            if (parent) {
                *parent = cur;
            }

            if (name) {
                *name = p;
            }

            if (e == EXT2_ET_FILE_NOT_FOUND) {
                return 0;
            }

            check(e, "lookup");

            return next;
        }

        if (e == EXT2_ET_FILE_NOT_FOUND) {
            fail("path parent missing");
        }

        check(e, "lookup");
        cur = next;
        p = slash + 1;
    }
}

/* Per-block reference counts of every in-use inode; NULL until a write needs to free blocks. */
static uint32_t *refs;
static blk64_t ref_blocks;

static int count_block(ext2_filsys fs, blk64_t *blk, e2_blkcnt_t cnt, blk64_t ref, int off,
                       void *priv) {
    (void)fs;
    (void)cnt;
    (void)ref;
    (void)off;
    (void)priv;

    if (*blk >= ref_blocks || refs[*blk] == UINT32_MAX) {
        fail("block reference out of bounds");
    }

    refs[*blk]++;

    return 0;
}

static void count_references(ext2_filsys fs) {
    ref_blocks = ext2fs_blocks_count(fs->super);
    refs = calloc((size_t)ref_blocks, sizeof *refs);

    if (!refs) {
        fail("allocation");
    }

    for (ext2_ino_t ino = 1; ino <= fs->super->s_inodes_count; ino++) {
        struct ext2_inode in;

        if (!ext2fs_test_inode_bitmap2(fs->inode_map, ino)) {
            continue;
        }

        check(ext2fs_read_inode(fs, ino, &in), "inode read");

        if (ino >= EXT2_FIRST_INODE(fs->super) && !in.i_links_count) {
            continue;
        }

        if (ext2fs_file_acl_block(fs, &in)) {
            blk64_t acl = ext2fs_file_acl_block(fs, &in);
            count_block(fs, &acl, 0, 0, 0, NULL);
        }

        if (ext2fs_inode_has_valid_blocks2(fs, &in)) {
            check(ext2fs_block_iterate3(fs, ino, BLOCK_FLAG_READ_ONLY, NULL, count_block, NULL),
                  "block scan");
        }
    }
}

static int release_block(ext2_filsys fs, blk64_t *blk, e2_blkcnt_t cnt, blk64_t ref, int off,
                         void *priv) {
    (void)cnt;
    (void)ref;
    (void)off;
    (void)priv;

    if (*blk >= ref_blocks || !refs[*blk]) {
        fail("block reference count underflow");
    }

    if (!--refs[*blk]) {
        ext2fs_block_alloc_stats2(fs, *blk, -1);
    }

    return 0;
}

/* Drops the data blocks of an inode, freeing those no other inode refers to, and leaves it an
 * empty file. The inode keeps its extended attributes. */
static void release_data(ext2_filsys fs, ext2_ino_t ino, struct ext2_inode *in) {
    if (!refs) {
        count_references(fs);
    }

    if (ext2fs_inode_has_valid_blocks2(fs, in)) {
        check(ext2fs_block_iterate3(fs, ino, BLOCK_FLAG_READ_ONLY, NULL, release_block, NULL),
              "block release");
    }

    check(ext2fs_read_inode(fs, ino, in), "inode reread");
    memset(in->i_block, 0, sizeof in->i_block);
    in->i_flags &= ~(EXT4_EXTENTS_FL | EXT4_INLINE_DATA_FL);
    in->i_blocks = 0;
    in->osd2.linux2.l_i_blocks_hi = 0;
    check(ext2fs_inode_size_set(fs, in, 0), "size reset");

    if (ext2fs_has_feature_extents(fs->super)) {
        ext2_extent_handle_t handle;
        check(ext2fs_extent_open2(fs, ino, in, &handle), "extent tree init");
        ext2fs_extent_free(handle);
    }

    check(ext2fs_write_inode(fs, ino, in), "inode write");
}

static void release_acl(ext2_filsys fs, ext2_ino_t ino, struct ext2_inode *in) {
    blk64_t acl = ext2fs_file_acl_block(fs, in);

    if (!acl) {
        return;
    }

    __u32 count = 0;
    check(ext2fs_adjust_ea_refcount3(fs, acl, NULL, -1, &count, ino), "xattr block release");
    release_block(fs, &acl, 0, 0, 0, NULL);
    ext2fs_file_acl_block_set(fs, in, 0);
}

static void set_label(ext2_filsys fs, ext2_ino_t ino, const char *label) {
    struct ext2_xattr_handle *h = NULL;

    check(ext2fs_xattrs_open(fs, ino, &h), "xattr open");
    check(ext2fs_xattrs_read(h), "xattr read");
    check(ext2fs_xattr_set(h, "security.selinux", label, strlen(label) + 1), "xattr set");
    check(ext2fs_xattrs_write(h), "xattr write");
    check(ext2fs_xattrs_close(&h), "xattr close");
}

static void set_owner(ext2_filsys fs, ext2_ino_t ino, const struct entry *e, unsigned type) {
    struct ext2_inode in;

    check(ext2fs_read_inode(fs, ino, &in), "inode read");
    in.i_mode = (__u16)(type | e->mode);
    in.i_uid = (__u16)e->uid;
    ext2fs_set_i_uid_high(in, 0);
    in.i_gid = (__u16)e->gid;
    ext2fs_set_i_gid_high(in, 0);
    in.i_ctime = FIXED_TIME;
    check(ext2fs_write_inode(fs, ino, &in), "inode write");
    set_label(fs, ino, e->label);
}

static void apply_dir(ext2_filsys fs, const struct entry *e) {
    ext2_ino_t parent;
    const char *name;
    ext2_ino_t ino = resolve(fs, e->path, &parent, &name);

    if (!ino) {
        check(ext2fs_mkdir(fs, parent, 0, name), "mkdir");
        ino = resolve(fs, e->path, NULL, NULL);
    }

    struct ext2_inode in;
    check(ext2fs_read_inode(fs, ino, &in), "inode read");

    if (!LINUX_S_ISDIR(in.i_mode)) {
        fail("directory entry names another file type");
    }

    set_owner(fs, ino, e, LINUX_S_IFDIR);
}

static void apply_file(ext2_filsys fs, struct entry *e) {
    ext2_ino_t parent;
    const char *name;
    ext2_ino_t ino = resolve(fs, e->path, &parent, &name);
    struct ext2_inode in;

    if (ino) {
        check(ext2fs_read_inode(fs, ino, &in), "inode read");

        if (!LINUX_S_ISREG(in.i_mode) || in.i_links_count != 1) {
            fail("file entry names a non-regular or linked file");
        }

        release_data(fs, ino, &in);
    } else {
        check(ext2fs_new_inode(fs, parent, LINUX_S_IFREG | 0644, 0, &ino), "inode allocation");
        check(ext2fs_link(fs, parent, name, ino, EXT2_FT_REG_FILE), "link");
        ext2fs_inode_alloc_stats2(fs, ino, +1, 0);
        memset(&in, 0, sizeof in);
        in.i_mode = LINUX_S_IFREG | 0644;
        in.i_links_count = 1;

        if (ext2fs_has_feature_extents(fs->super)) {
            ext2_extent_handle_t handle;
            check(ext2fs_extent_open2(fs, ino, &in, &handle), "extent tree init");
            ext2fs_extent_free(handle);
        }

        check(ext2fs_write_new_inode(fs, ino, &in), "inode write");
    }

    ext2_file_t file;
    check(ext2fs_file_open(fs, ino, EXT2_FILE_WRITE, &file), "file open");
    e->bytes = copy_source(e, file);
    check(ext2fs_file_set_size2(file, e->bytes), "file size");
    check(ext2fs_file_close(file), "file close");
    check(ext2fs_read_inode(fs, ino, &in), "inode read");
    in.i_mtime = FIXED_TIME;
    in.i_atime = FIXED_TIME;
    check(ext2fs_write_inode(fs, ino, &in), "inode write");
    set_owner(fs, ino, e, LINUX_S_IFREG);
}

static int dir_entry_count(struct ext2_dir_entry *dirent, int offset, int blocksize, char *buf,
                           void *priv) {
    (void)offset;
    (void)blocksize;
    (void)buf;
    int len = ext2fs_dirent_name_len(dirent);

    if (!(len == 1 && dirent->name[0] == '.') &&
        !(len == 2 && dirent->name[0] == '.' && dirent->name[1] == '.')) {
        ++*(unsigned *)priv;
    }

    return 0;
}

static void apply_remove(ext2_filsys fs, const struct entry *e) {
    ext2_ino_t parent;
    const char *name;
    ext2_ino_t ino = resolve(fs, e->path, &parent, &name);
    struct ext2_inode in;

    if (!ino) {
        fail("removed path is missing");
    }

    check(ext2fs_read_inode(fs, ino, &in), "inode read");
    const int dir = LINUX_S_ISDIR(in.i_mode);

    if (dir) {
        unsigned children = 0;
        check(ext2fs_dir_iterate(fs, ino, 0, NULL, dir_entry_count, &children), "dir scan");

        if (children) {
            fail("removed directory is not empty");
        }
    }

    check(ext2fs_unlink(fs, parent, name, ino, 0), "unlink");

    if (dir) {
        struct ext2_inode up;
        check(ext2fs_read_inode(fs, parent, &up), "parent read");

        if (up.i_links_count > 2) {
            up.i_links_count--;
        }

        check(ext2fs_write_inode(fs, parent, &up), "parent write");
        in.i_links_count = 0;
    } else if (in.i_links_count) {
        in.i_links_count--;
    }

    if (in.i_links_count) {
        in.i_ctime = FIXED_TIME;
        check(ext2fs_write_inode(fs, ino, &in), "inode write");

        return;
    }

    release_data(fs, ino, &in);
    release_acl(fs, ino, &in);
    in.i_links_count = 0;
    in.i_dtime = FIXED_TIME;
    check(ext2fs_write_inode(fs, ino, &in), "inode write");
    ext2fs_inode_alloc_stats2(fs, ino, -1, dir);
}

static void verify_label(ext2_filsys fs, ext2_ino_t ino, const char *label) {
    struct ext2_xattr_handle *h = NULL;
    void *value = NULL;
    size_t len = 0;

    check(ext2fs_xattrs_open(fs, ino, &h), "verify xattr open");
    check(ext2fs_xattrs_read(h), "verify xattr read");
    check(ext2fs_xattr_get(h, "security.selinux", &value, &len), "verify label missing");

    if (len != strlen(label) + 1 || memcmp(value, label, len)) {
        fail("verify label differs");
    }

    ext2fs_free_mem(&value);
    check(ext2fs_xattrs_close(&h), "verify xattr close");
}

static void verify_content(ext2_filsys fs, ext2_ino_t ino, const struct entry *e) {
    static unsigned char buf[1 << 16];
    ext2_file_t file;
    __u64 size;
    Sha256 ctx;
    char out[65];

    check(ext2fs_file_open(fs, ino, 0, &file), "verify open");
    check(ext2fs_file_get_lsize(file, &size), "verify size");

    if (size != e->bytes) {
        fail("verify size differs");
    }

    sha256_init(&ctx);

    for (__u64 at = 0; at < size;) {
        unsigned got = 0, want = (unsigned)(size - at < sizeof buf ? size - at : sizeof buf);
        check(ext2fs_file_read(file, buf, want, &got), "verify read");

        if (got != want) {
            fail("verify short read");
        }

        sha256_update(&ctx, buf, got);
        at += got;
    }

    check(ext2fs_file_close(file), "verify close");
    hex(&ctx, out);

    if (strcmp(out, e->sha)) {
        fail("verify content differs");
    }
}

static void verify(ext2_filsys fs, const struct entry *entries, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const struct entry *e = &entries[i];

        if (e->kind == GROW) {
            if (ext2fs_blocks_count(fs->super) != e->blocks) {
                fail("verify grown block count differs");
            }

            continue;
        }

        ext2_ino_t ino = resolve(fs, e->path, NULL, NULL);

        if (e->kind == REMOVE) {
            if (ino) {
                fail("verify removed path still present");
            }

            continue;
        }

        if (!ino) {
            fail("verify path missing");
        }

        struct ext2_inode in;
        check(ext2fs_read_inode(fs, ino, &in), "verify inode");
        const unsigned type = e->kind == DIR_ENTRY ? LINUX_S_IFDIR : LINUX_S_IFREG;

        if ((in.i_mode & LINUX_S_IFMT) != type || (in.i_mode & 07777) != e->mode ||
            inode_uid(in) != e->uid || inode_gid(in) != e->gid ||
            (type == LINUX_S_IFREG && in.i_links_count != 1)) {
            fail("verify type, mode or owner differs");
        }

        verify_label(fs, ino, e->label);

        if (e->kind == FILE_ENTRY) {
            verify_content(fs, ino, e);
        }
    }
}

static ext2_filsys open_fs(const char *image, uint64_t offset, uint64_t extent, int flags) {
    ext2_filsys fs = NULL;
    char opt[64];

    snprintf(opt, sizeof opt, "offset=%llu", (unsigned long long)offset);
    check(ext2fs_open2(image, opt, flags | EXT2_FLAG_64BITS, 0, 0, default_io_manager, &fs),
          "ext4 open");

    if ((fs->super->s_state & EXT2_ERROR_FS) || !(fs->super->s_state & EXT2_VALID_FS) ||
        ext2fs_has_feature_journal_needs_recovery(fs->super)) {
        fail("ext4 requires a clean unmounted filesystem");
    }

    if (ext2fs_has_feature_inline_data(fs->super) || ext2fs_has_feature_bigalloc(fs->super) ||
        ext2fs_has_feature_encrypt(fs->super) || ext2fs_has_feature_casefold(fs->super) ||
        ext2fs_has_feature_verity(fs->super)) {
        fail("unsupported ext4 feature");
    }

    uint64_t blocks = ext2fs_blocks_count(fs->super);

    if (!blocks || blocks > extent / fs->blocksize) {
        fail("ext4 exceeds partition");
    }

    fs->now = FIXED_TIME;

    return fs;
}

/* Grows the filesystem with the resize2fs engine. Without reserved descriptor blocks the grown
 * filesystem must keep its descriptor block count, so no existing block has to move. */
static void grow(const char *image, uint64_t offset, uint64_t extent, unsigned long long blocks) {
    ext2_filsys fs = open_fs(image, offset, extent, EXT2_FLAG_RW);
    const blk64_t old = ext2fs_blocks_count(fs->super);

    if (blocks <= old || blocks > extent / fs->blocksize) {
        fail("grow needs more blocks within the partition");
    }

    const unsigned long long groups =
            (blocks - fs->super->s_first_data_block + EXT2_BLOCKS_PER_GROUP(fs->super) - 1) /
            EXT2_BLOCKS_PER_GROUP(fs->super);
    const unsigned long long descriptors = (groups + EXT2_DESC_PER_BLOCK(fs->super) - 1) /
                                           EXT2_DESC_PER_BLOCK(fs->super);

    if (ext2fs_has_feature_meta_bg(fs->super) ||
        descriptors > fs->desc_blocks + fs->super->s_reserved_gdt_blocks) {
        fail("grow needs more group descriptor blocks");
    }

    blk64_t size = blocks;
    check(resize_fs(fs, &size, 0, NULL), "grow");

    if (size != blocks) {
        fail("grown block count differs");
    }
}

int main(int argc, char **argv) {
    helper_binary_stdout();

    if (argc != 7 || !helper_absolute(argv[1]) || !valid_hash(argv[2]) || !valid_hash(argv[6])) {
        fail("usage: IMAGE IMAGE_SHA256 OFFSET EXTENT MANIFEST MANIFEST_SHA256");
    }

    unsigned long long offset, extent;

    if (!decimal(argv[3], 1ULL << 40, &offset) || !decimal(argv[4], 1ULL << 40, &extent) ||
        !extent || offset % 4096 || extent % 4096) {
        fail("offset and extent must be 4096-aligned decimals");
    }

    size_t len, count;
    char *text = read_manifest(argv[5], argv[6], &len);
    struct entry *entries = parse(text, len, &count);

    for (size_t i = 0; i < count; i++) {
        if (entries[i].kind == FILE_ENTRY) {
            entries[i].bytes = copy_source(&entries[i], NULL);
        }
    }

    HelperIdentity before, now;
    HelperFile file;

    if (!helper_open(argv[1], NULL, &file, &before) || !helper_canonical(&file, argv[1]) ||
        offset > before.size || extent > before.size - offset) {
        fail("unaliased canonical image containing the extent required");
    }

    char whole[65], outside[65], after[65];
    image_hashes(&file, before.size, offset, extent, whole, outside);
    helper_close(&file);

    if (strcmp(whole, argv[2])) {
        fail("image hash mismatch");
    }

    ext2_filsys fs = open_fs(argv[1], offset, extent, 0);
    check(ext2fs_close_free(&fs), "preflight close");

    if (!helper_open(argv[1], &before, &file, &now)) {
        fail("image changed before write");
    }

    helper_close(&file);

    if (count && entries[0].kind == GROW) {
        grow(argv[1], offset, extent, entries[0].blocks);
    }

    fs = open_fs(argv[1], offset, extent, EXT2_FLAG_RW);
    check(ext2fs_read_bitmaps(fs), "bitmap read");

    for (size_t i = 0; i < count; i++) {
        switch (entries[i].kind) {
        case GROW:
            break;
        case DIR_ENTRY:
            apply_dir(fs, &entries[i]);
            break;
        case FILE_ENTRY:
            apply_file(fs, &entries[i]);
            break;
        case REMOVE:
            apply_remove(fs, &entries[i]);
            break;
        }
    }

    check(ext2fs_close_free(&fs), "write close");
    fs = open_fs(argv[1], offset, extent, 0);
    verify(fs, entries, count);
    printf("blocks=%llu free_blocks=%llu free_inodes=%u\n",
           (unsigned long long)ext2fs_blocks_count(fs->super),
           (unsigned long long)ext2fs_free_blocks_count(fs->super), fs->super->s_free_inodes_count);
    check(ext2fs_close_free(&fs), "verify close");

    if (!helper_open(argv[1], &before, &file, &now)) {
        fail("image identity changed");
    }

    image_hashes(&file, now.size, offset, extent, NULL, after);
    helper_close(&file);

    if (strcmp(outside, after)) {
        fail("bytes outside the extent changed");
    }

    free(entries);
    free(text);
    free(refs);

    return 0;
}
