#include "ceasy2.h"

#if !defined(CEASY_PLATFORM_WASM)
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#endif // WASM

#ifdef CEASY_PLATFORM_WINDOWS
    #include <windows.h>
#elif defined(CEASY_PLATFORM_POSIX)
    #include <sys/mman.h>
    #include <unistd.h>
#elif defined(CEASY_PLATFORM_WASM)
    #include "ceasy_wasm.h"
#endif

static inline size_t align_up(size_t x, size_t a)   { return (x + a - 1) & ~(a - 1); }
static inline size_t align_down(size_t x, size_t a) { return x & ~(a - 1); }

size_t cz_os_page_size() {
#ifdef CEASY_PLATFORM_WINDOWS
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (size_t)si.dwPageSize;
#elif defined(CEASY_PLATFORM_POSIX)
    long ps = sysconf(_SC_PAGESIZE);
    return ps > 0 ? (size_t)ps : 4096;
#elif defined(CEASY_PLATFORM_WASM)
    return 65536;
#endif
}

void *cz_os_reserve_memory(size_t size) {
    size_t ps = cz_os_page_size();
    size = align_up(size, ps);
#ifdef CEASY_PLATFORM_WINDOWS
    return VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_READWRITE);
#elif defined(CEASY_PLATFORM_POSIX)
    void *mem = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return (mem == MAP_FAILED) ? NULL : mem;
#elif defined(CEASY_PLATFORM_WASM)
    return malloc(size);
#endif
}

bool cz_os_commit_memory(void *ptr, size_t size) {
    if (!ptr || size == 0) return false; // avoid mprotect(...,0)
#ifdef CEASY_PLATFORM_WINDOWS
    void *p = VirtualAlloc(ptr, size, MEM_COMMIT, PAGE_READWRITE);
    return p != NULL;
#elif defined(CEASY_PLATFORM_POSIX)
    // mprotect requires page-aligned ptr; caller guarantees it
    return mprotect(ptr, size, PROT_READ | PROT_WRITE) == 0;
#elif defined(CEASY_PLATFORM_WASM)
    return true;
#endif
}

void cz_os_uncommit_memory(void *ptr, size_t size) {
#if defined(CEASY_PLATFORM_WINDOWS)
    VirtualFree(ptr, size, MEM_DECOMMIT);
#elif defined(CEASY_PLATFORM_POSIX)
    // On POSIX, MADV_DONTNEED discards the physical pages but keeps the address space reserved
    madvise(ptr, size, MADV_DONTNEED);
#elif defined(CEASY_PLATFORM_POSIX)
    return true;
#endif
}

bool cz_os_release_memory(void *ptr, size_t size) {
#if defined(CEASY_PLATFORM_WINDOWS)
    return VirtualFree(ptr, 0, MEM_RELEASE) != 0;
#elif defined(CEASY_PLATFORM_POSIX)
    return munmap(ptr, size) == 0;
#elif defined(CEASY_PLATFORM_WASM)
    free(ptr);
    return true;
#endif
}

// ---------------- Arena API ----------------

#if defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define CZ_ASAN 1
#  endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#  define CZ_ASAN 1
#endif

#ifdef CZ_ASAN
#include <sanitizer/asan_interface.h>

static inline void cz_asan_poison(void *ptr, size_t size) {
    __asan_poison_memory_region(ptr, size);
}

static inline void cz_asan_unpoison(void *ptr, size_t size) {
    __asan_unpoison_memory_region(ptr, size);
}
#endif

static bool cz_arena_init(czArena *arena, size_t capacity) {
    if (!arena) return false;
    size_t ps = cz_os_page_size();
    capacity = align_up(capacity, ps); // reserve whole pages
    arena->memory = cz_os_reserve_memory(capacity);
    if (!arena->memory) return false;

    arena->reserved  = capacity;
    arena->committed = 0;               // keep this page-aligned invariant
    arena->pos       = 0;

#ifdef CZ_ASAN
    cz_asan_poison(arena->memory, capacity);
#endif

    return true;
}

static void cz_arena_deinit(czArena *arena) {
    if (!arena) return;

    if (arena->memory)
        cz_os_release_memory(arena->memory, arena->reserved);
    
    if (arena->mutex) {
        cz_mutex_destroy(arena->mutex);
    }
}


_Thread_local czArena cz_temp_arena;
static        czArena cz_perm_arena;

czArena *cz_temp() {
    if (!cz_temp_arena.memory) {
        cz_arena_init(&cz_temp_arena, MB(64));
    }
    return &cz_temp_arena;
}

void cz_temp_reset() {
    cz_arena_reset(&cz_temp_arena);
}

static void cz_perm_deinit() {
    cz_arena_deinit(&cz_perm_arena);
}

czArena *cz_perm() {
    if (!cz_perm_arena.memory) {
        cz_perm_arena.mutex = cz_mutex_create();
        cz_arena_init(&cz_perm_arena, MB(64));

#if defined(CEASY_PLATFORM_POSIX) || defined(CEASY_PLATFORM_WINDOWS)
        if (atexit(&cz_perm_deinit) != 0) {
            cz_log(CZ_ERROR, "Failed to register cz_perm_deinit.");
        }
#endif
    }

    return &cz_perm_arena;
}

czArena *cz_arena_create_with(size_t capacity) {
    czArena *arena = (czArena*)calloc(1, sizeof(czArena));
    if (!arena) return NULL;
    
    if (!cz_arena_init(arena, capacity)) {
        free(arena);
        return NULL;
    }

    return arena;
}

czArena *cz_arena_create() {
#ifdef CEASY_PLATFORM_WASM
    return cz_arena_create_with(KB(64));
#else
    return cz_arena_create_with(MB(64));
#endif
}

void cz_arena_destroy(czArena *arena) {
    if (!arena) return;
    cz_arena_deinit(arena);
    free(arena);
}

#define align_pow2(x,b)     (((x) + (b) - 1)&(~((b) - 1)))

void *cz_arena_push_uninit(czArena *arena, u64 size, u64 align) {
    void *result = NULL;

    size_t ps = cz_os_page_size();
    size_t aligned_pos;
    size_t new_pos;

    if (!arena || size == 0 || align == 0) goto done;

    if (arena->mutex) {
        cz_mutex_lock(arena->mutex);
    }

    // Aligned position
    aligned_pos = align_pow2(arena->pos, (size_t)align);
    new_pos = aligned_pos + (size_t)size;


    // Bounds check
    if (new_pos < aligned_pos || new_pos > arena->reserved) {
        cz_log(CZ_ERROR, "Allocation would overflow arena bounds");
        goto done;
    }

    // Commit pages if needed
    if (new_pos > arena->committed) {
        // Cover [arena->committed, new_pos) with whole pages
        size_t start_page = align_down(arena->committed, ps);
        size_t end_page   = align_up(new_pos, ps);

        // If both are in the same page, we still need to enable that page
        if (end_page == start_page)
            end_page = start_page + ps;

        void *commit_ptr  = (char*)arena->memory + start_page;
        size_t commit_sz  = end_page - start_page;

        if (!cz_os_commit_memory(commit_ptr, commit_sz)) {
#if defined(CEASY_PLATFORM_WINDOWS)
            DWORD e = GetLastError();
            cz_log(CZ_ERROR, "Commit failed: ptr=%p size=%zu (err=%lu)", commit_ptr, commit_sz, (unsigned long)e);
#elif defined(CEASY_PLATFORM_POSIX)
            cz_log(CZ_ERROR, "Commit failed: ptr=%p size=%zu (errno=%d)", commit_ptr, commit_sz, errno);
#endif
            goto done;
        }

        arena->committed = end_page; // keep page-aligned
    }


#ifdef CZ_ASAN
    cz_asan_unpoison(arena->memory + aligned_pos, size);
#endif

    result = (char*)arena->memory + aligned_pos;
    arena->pos = new_pos;
done:

    if (arena->mutex) {
        cz_mutex_unlock(arena->mutex);
    }

    return result;
}

void *cz_arena_push(czArena *arena, u64 size, u64 align) {
    void *ptr = cz_arena_push_uninit(arena, size, align);
    if (!ptr) return NULL;
    memset(ptr, 0, size);
    return ptr;
}

u64 cz_arena_pos(czArena *arena) {
    if (arena->mutex) {
        cz_mutex_lock(arena->mutex);
    }
    u64 pos = (u64)arena->pos;
    if (arena->mutex) {
        cz_mutex_unlock(arena->mutex);
    }
    return pos;
}

void cz_arena_pop(czArena *arena, u64 size) {
    assert(size <= cz_arena_pos(arena));
    cz_arena_pop_to(arena, cz_arena_pos(arena) - size);
}

void cz_arena_pop_to(czArena *arena, u64 pos) {
    if (arena->mutex) {
        cz_mutex_lock(arena->mutex);
    }

    assert(pos <= arena->pos);

#ifdef CZ_ASAN
    if (pos < arena->pos) {
        void *poison_ptr = (char*)arena->memory + pos;
        size_t poison_sz = arena->pos - pos;
        cz_asan_poison(poison_ptr, poison_sz);
    }
#endif

    if (pos < arena->pos) {
        void *uncommit_ptr = (char*)arena->memory + pos;
        size_t uncommit_sz = arena->pos - pos;
        cz_os_uncommit_memory(uncommit_ptr, uncommit_sz);
    }

    arena->pos = (size_t)pos;

    if (arena->mutex) {
        cz_mutex_unlock(arena->mutex);
    }
}

void cz_arena_reset(czArena *arena) {
    cz_arena_pop_to(arena, 0);
}

void *cz_arena_copy(czArena *arena, void *mem, u64 bytes, u64 align) {
    void *dup = cz_arena_push_uninit(arena, bytes, align);
    memcpy(dup, mem, bytes);
    return dup;
}

czTemp cz_temp_begin(czArena *arena) {
  u64 pos = cz_arena_pos(arena);
  czTemp temp;
  temp.arena = arena;
  temp.pos = pos;
  return temp;
}

void cz_temp_end(czTemp temp) {
  cz_arena_pop_to(temp.arena, temp.pos);
}

czString cz_sprintv(czArena *arena, const char *fmt, va_list args) {
    va_list args_copy;
    va_copy(args_copy, args);

    // Figure out how many bytes we need (not counting null terminator)
    int needed = vsnprintf(NULL, 0, fmt, args_copy);
    va_end(args_copy);

    assert(needed >= 0);

    size_t size = (size_t)needed;

    // Allocate space in arena (+1 for null terminator)
    char *buffer = cz_arena_push_array(arena, char, size + 1);
    vsnprintf(buffer, size + 1, fmt, args);

    czString result;
    result.items = buffer;
    result.count = size;
    return result;
}

czString cz_sprint(czArena *arena, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    czString result = cz_sprintv(arena, fmt, args);
    va_end(args);
    return result;
}

czString cz_string_cat(czArena *arena, czString a, czString b) {
    czString result;
    result.count = a.count + b.count;

    result.items = cz_arena_push_array(arena, char, result.count + 1);
    result.items[result.count] = '\0';

    memcpy(result.items, a.items, a.count);
    memcpy(result.items + a.count, b.items, b.count);

    return result;
}

czString cz_substr(czString string, u64 start, s64 count) {
    if (start >= string.count) {
        czString str = cz_string(NULL, 0);
        return str; // Return empty view if start is out of bounds
    }

    if (count == -1 || start + count > string.count) {
        count = string.count - start; // Take the rest of the string
    }

    czString str;
    str.items = string.items + start;
    str.count = count;

    return str;
}

czString cz_string_chop(czString string, u64 amount) {
    string.count -= MIN(string.count, amount);
    return string;
}

czString cz_string_skip(czString string, u64 amount) {
    amount = MIN(string.count, amount);
    string.items += amount;
    string.count -= amount;
    return string;
}

czString cz_string(char *items, u64 count) {
    czString string;
    string.items = items;
    string.count = count;
    return string;
}

czString cz_string_from_cstr(char *cstr) {
    return cz_string(cstr, (u64) strlen(cstr));
}

// Check if string starts with prefix
bool cz_string_starts_with(czString string, czString prefix) {
    if (prefix.count > string.count) return false;
    return memcmp(string.items, prefix.items, prefix.count) == 0;
}

// Check if string ends with suffix
bool cz_string_ends_with(czString string, czString suffix) {
    if (suffix.count > string.count) return false;
    return memcmp(string.items + (string.count - suffix.count),
                  suffix.items, suffix.count) == 0;
}

// Find first occurrence of needle in haystack, return index or -1 if not found
s64 cz_string_find(czString haystack, czString needle) {
    if (needle.count == 0 || needle.count > haystack.count) return -1;
    for (u64 i = 0; i <= haystack.count - needle.count; i++) {
        if (memcmp(haystack.items + i, needle.items, needle.count) == 0) {
            return (s64)i;
        }
    }
    return -1;
}

s64 cz_string_find_reverse(czString haystack, czString needle) {
    if (needle.count == 0 || needle.count > haystack.count) return -1;
    
    for (u64 i = haystack.count - needle.count; i != (u64)-1; i--) {
        if (memcmp(haystack.items + i, needle.items, needle.count) == 0) {
            return (s64)i;
        }
    }
    return -1;
}

// Check if two strings are exactly equal
bool cz_string_matches(czString a, czString b) {
    if (a.count != b.count) return false;
    return memcmp(a.items, b.items, a.count) == 0;
}

// Replace all occurrences of 'needle' with 'replacement', allocating in arena
czString cz_string_replace(czArena *arena, czString string, czString needle, czString replacement) {
    if (needle.count == 0) return string; // avoid infinite loop

    // Count how many matches exist
    u64 match_count = 0;
    for (u64 i = 0; i <= string.count - needle.count; ) {
        if (memcmp(string.items + i, needle.items, needle.count) == 0) {
            match_count++;
            i += needle.count;
        } else {
            i++;
        }
    }

    if (match_count == 0) return string; // no matches -> return original view

    // Compute new size
    u64 new_count = string.count +
                    match_count * (replacement.count - needle.count);

    czString result;
    result.count = new_count;
    result.items = cz_arena_push_array(arena, char, new_count + 1);

    char *dst = result.items;
    const char *src = string.items;
    u64 i = 0;
    while (i < string.count) {
        if (i <= string.count - needle.count &&
            memcmp(src + i, needle.items, needle.count) == 0) {
            memcpy(dst, replacement.items, replacement.count);
            dst += replacement.count;
            i   += needle.count;
        } else {
            *dst++ = src[i++];
        }
    }

    result.items[new_count] = '\0';
    return result;
}


czStringList cz_string_split(czArena *arena, czString string, czString delim) {
    czStringList list;
    memset(&list, 0, sizeof(list));
    cz_da_init(&list, arena, 32);

    s64 location = cz_string_find(string, delim);
    while (location != -1) {
        cz_append(&list, cz_substr(string, 0, location));
        string = cz_string_skip(string, location + delim.count);
        location = cz_string_find(string, delim);
    }

    cz_append(&list, string);

    return list;
}

czString cz_string_alloc(czArena *arena, size_t count) {
    czString string;
    string.items = cz_arena_push_array(arena, char, count);
    string.count = count;
    return string;
}

void cz_string_builder_init(czStringBuilder *sb, czArena *arena, u64 initial_capacity) {
    cz_da_init(sb, arena, initial_capacity);
}

void cz_string_builder_append(czStringBuilder *sb, czString string) {
    if (sb->delimiter.count) {
        if (sb->count == 0) {
            if (sb->prefix_delimiter) {
                cz_append_many(sb, sb->delimiter.items, sb->delimiter.count);
            }
        } else {
            cz_append_many(sb, sb->delimiter.items, sb->delimiter.count);
        }
    }

    cz_append_many(sb, string.items, string.count);
}

void cz_string_builder_reset(czStringBuilder *sb) {
    sb->count = 0;
}

u64 cz_bprintv(czStringBuilder *sb, const char *fmt, va_list args) {
    czString string = cz_sprintv(sb->arena, fmt, args);
    cz_string_builder_append(sb, string);
    return string.count;
}

u64 cz_bprint(czStringBuilder *sb, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    u64 result = cz_bprintv(sb, fmt, args);
    va_end(args);
    return result;
}

czString cz_build_string(czStringBuilder *sb) {
    if (sb->delimiter.count && sb->postfix_delimiter) {
        cz_append_many(sb, sb->delimiter.items, sb->delimiter.count);
    }

    cz_append(sb, '\0');
    sb->count -= 1;

    return cz_string(sb->items, sb->count);
}

czString cz_string_skip_to(czString string, char character) {
    for (u64 i = 0; i < string.count; ++i) {
        if (string.items[i] == character) {
            return cz_string_skip(string, i + 1);
        }
    }
    return cz_string(NULL, 0);
}

czString cz_string_skip_to_last(czString string, char character) {
    for (u64 i = string.count - 1; i > 0; --i) {
        if (string.items[i] == character) {
            return cz_string_skip(string, i + 1);
        }
    }
    return cz_string(NULL, 0);
}

czString cz_string_chop_to_first(czString string, char character) {
    for (u64 i = 0; i < string.count; ++i) {
        if (string.items[i] == character) {
            return cz_string_chop(string, string.count - i);
        }
    }
    return cz_string(NULL, 0);
}

czString cz_string_chop_to(czString string, char character) {
    for (u64 i = string.count - 1; i != (u64)-1; --i) {
        if (string.items[i] == character) {
            return cz_string_chop(string, string.count - i);
        }
    }
    return cz_string(NULL, 0);
}

czString cz_string_skip_whitespace(czString string) {
    for (u64 i = 0; i < string.count; ++i) {
        if (!isspace(string.items[i])) {
            return cz_string_skip(string, i);
        }
    }
    return cz_string(NULL, 0);
}

czString cz_string_chop_whitespace(czString string) {
    for (u64 i = string.count - 1; i >= 0; --i) {
        if (!isspace(string.items[i])) {
            return cz_string_chop(string, string.count - i - 1);
        }
    }
    return cz_string(NULL, 0);
}

czString cz_string_skip_s64(czString string, s64 *number) {
    *number = 0;
    
    if (string.count == 0) {
        return string;
    }

    u64 i = 0;

    // Check for sign
    s64 sign = 1;
    if (string.items[i] == '-') {
        sign = -1;
        i++;
    } else if (string.items[i] == '+') {
        i++;
    }

    // Parse digits
    s64 value = 0;
    bool found_digit = false;
    while (i < string.count && string.items[i] >= '0' && string.items[i] <= '9') {
        found_digit = true;
        value = value * 10 + (string.items[i] - '0');
        i++;
    }

    if (found_digit) {
        *number = value * sign;
        return cz_string_skip(string, i);
    } else {
        return string;  // No number found
    }
}

void cz_log(czLogSeverity severity, const char *fmt, ...) {
    if (severity < CZ_LOG_LEVEL) {
        return; // Filter out lower-severity logs
    }

    const char *prefix;
    switch (severity) {
        case CZ_INFO:    prefix = "INFO: ";    break;
        case CZ_WARNING: prefix = "WARNING: "; break;
        case CZ_ERROR:   prefix = "ERROR: ";   break;
        case CZ_NO_LOGGING: return;
    }

#if defined(CEASY_PLATFORM_WINDOWS) || defined(CEASY_PLATFORM_POSIX)
    FILE *file = stdout;
    if (severity > CZ_INFO) {
        file = stderr;
    }

    // Print the prefix
    fprintf(file, "%s", prefix);

    // Handle variadic arguments
    va_list args;
    va_start(args, fmt);
    vfprintf(file, fmt, args);
    va_end(args);

    fprintf(file, "\n"); // Ensure newline
#elif defined(CEASY_PLATFORM_WASM)
    printf("%s", prefix);

    // Handle variadic arguments
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);

    printf("\n"); // Ensure newline
#endif
}

static const char *cz_fix_path(const char *path) {
    czString str = cz_string_from_cstr((char*) path);

    if (cz_string_starts_with(str, cz_str_lit("~"))) {
#if defined(CEASY_PLATFORM_WINDOWS)
        const char *home = getenv("USERPROFILE");
#elif defined(CEASY_PLATFORM_POSIX)
        const char *home = getenv("HOME");
#else
        const char *home = ".";
#endif

        czString replacement = cz_string_from_cstr((char*)home);

        // skip the "~" and concatenate the rest
        str = cz_string_skip(str, 1); 
        str = cz_string_cat(cz_temp(), replacement, str); 
    }

    return str.items;
}

bool cz_read_entire_file(czString *result, czArena *arena, const char *path) {
#if defined(CEASY_PLATFORM_WINDOWS) || defined(CEASY_PLATFORM_POSIX)
    path = cz_fix_path(path);

    if (path == NULL) {
        cz_log(CZ_ERROR, "Could read file with null path.");
        return false;
    }
    assert(result->items == NULL);

    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        cz_log(CZ_ERROR, "Could not open '%s' for reading.", path);
        return false;
    }

    // WARNING: On binary streams SEEK_END could not be found,
    // using fseek() and ftell() could not work in some (rare) cases
    fseek(file, 0, SEEK_END);
    size_t size = ftell(file);
    fseek(file, 0, SEEK_SET);

    if (size > 0) {
        *result = cz_string_alloc(arena, size + 1);

        // NOTE: fread() returns number of read elements instead of bytes, so we read [1 byte, size elements]
        result->count = fread(result->items, sizeof(char), size, file);
        result->items[result->count] = '\0';

        if (result->count != size) {
            cz_log(CZ_ERROR, "Could only partially read contents from '%s'. %lu of %lu bytes", path, result->count, size);
            fclose(file);
            return false;
        }
    }
    fclose(file);

    return true;
#elif defined(CEASY_PLATFORM_WASM)
    return false;
#endif
}

bool cz_write_entire_file(const char *path, czString contents) {
#if defined(CEASY_PLATFORM_WINDOWS) || defined(CEASY_PLATFORM_POSIX)
    path = cz_fix_path(path);

    FILE *f = fopen(path, "wb");
    if (contents.count == 0 || !f) {
        cz_log(CZ_ERROR, "Could not write to '%s'.", path);
        return false;
    }

    size_t r = fwrite(contents.items, sizeof(char), contents.count, f);
    fclose(f);

    return r == contents.count;
#elif defined(CEASY_PLATFORM_WASM)
    return false;
#endif
}

#ifdef CEASY_PLATFORM_POSIX
#include <sys/stat.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
#include <dirent.h>
#if defined(__APPLE__)
# include <dispatch/dispatch.h>
#else
# include <semaphore.h>
#endif
#include <errno.h>

bool cz_get_file_modified_time(long *time, const char *path) {
    path = cz_fix_path(path);

    if (time == NULL || path == NULL) {
        return false; // Invalid arguments
    }

    struct stat file_stat;
    if (stat(path, &file_stat) != 0) {
        return false; // Failed to get file status
    }

    *time = file_stat.st_mtime; // Set the modification time
    return true;
}

// Global variable to store the initial timestamp
static struct timespec _cz_start_time;

void cz_init_timer() {
    clock_gettime(CLOCK_MONOTONIC, &_cz_start_time);
}

double cz_seconds_since_init() {
    struct timespec current_time;
    clock_gettime(CLOCK_MONOTONIC, &current_time);

    // Calculate the elapsed time in seconds
    double elapsed = (current_time.tv_sec - _cz_start_time.tv_sec) +
                     (current_time.tv_nsec - _cz_start_time.tv_nsec) / 1e9;
    return elapsed;
}

bool cz_get_file_size(long *size, const char *path) {
    path = cz_fix_path(path);

    if (size == NULL || path == NULL) {
        return false; // Invalid arguments
    }

    struct stat file_stat;
    if (stat(path, &file_stat) != 0) {
        return false; // Failed to get file status
    }

    *size = file_stat.st_size; // File size in bytes
    return true;
}

struct czThread {
    pthread_t handle;
};

struct czMutex {
    pthread_mutex_t handle;
};

#if defined(__APPLE__)
struct czSemaphore {
    dispatch_semaphore_t handle;
};
#else
struct czSemaphore {
    sem_t handle;
};
#endif

struct czCondVar {
    pthread_cond_t handle;
};

static void *thread_entry(void *arg) {
    czCallbackFunction *fn_and_arg = (czCallbackFunction*) arg;
    void (*fn)(void*) = (void (*)(void*))fn_and_arg[0];
    void *fn_arg = (void*)fn_and_arg[1];
    free(fn_and_arg);
    fn(fn_arg);
    return NULL;
}

czThread *cz_run_thread(void (*function)(void *arg), void *arg) {
    czThread *t = (czThread*) malloc(sizeof(czThread));
    void **fn_and_arg = (void**) malloc(2 * sizeof(void*));
    fn_and_arg[0] = (void*)function;
    fn_and_arg[1] = arg;
    pthread_create(&t->handle, NULL, thread_entry, fn_and_arg);
    return t;
}

void cz_wait_for_thread(czThread *thread) {
    pthread_join(thread->handle, NULL);
    free(thread);
}

void cz_sleep_for_ms(long milliseconds) {
    usleep(milliseconds * 1000);
}

czMutex *cz_mutex_create() {
    czMutex *m = (czMutex*) malloc(sizeof(czMutex));
    pthread_mutex_init(&m->handle, NULL);
    return m;
}

void cz_mutex_destroy(czMutex *mutex) {
    pthread_mutex_destroy(&mutex->handle);
    free(mutex);
}

void cz_mutex_lock(czMutex *mutex) {
    pthread_mutex_lock(&mutex->handle);
}

void cz_mutex_unlock(czMutex *mutex) {
    pthread_mutex_unlock(&mutex->handle);
}

czSemaphore *cz_semaphore_create(int initial) {
    czSemaphore *s = (czSemaphore*) malloc(sizeof(czSemaphore));
#if defined(__APPLE__)
    s->handle = dispatch_semaphore_create(initial);
#else
    sem_init(&s->handle, 0, initial);
#endif
    return s;
}

void cz_semaphore_destroy(czSemaphore *semaphore) {
#if defined(__APPLE__)
    // dispatch_semaphore_t is reference counted
    // So we just release
    dispatch_release(semaphore->handle);
#else
    sem_destroy(&semaphore->handle);
#endif
    free(semaphore);
}

void cz_semaphore_signal(czSemaphore *semaphore) {
#if defined(__APPLE__)
    dispatch_semaphore_signal(semaphore->handle);
#else
    sem_post(&semaphore->handle);
#endif
}

void cz_semaphore_wait(czSemaphore *semaphore) {
#if defined(__APPLE__)
    dispatch_semaphore_wait(semaphore->handle, DISPATCH_TIME_FOREVER);
#else
    while (sem_wait(&semaphore->handle) == -1 && errno == EINTR);
#endif
}

czCondVar *cz_condvar_create() {
    czCondVar *cv = (czCondVar*) malloc(sizeof(czCondVar));
    pthread_cond_init(&cv->handle, NULL);
    return cv;
}

void cz_condvar_destroy(czCondVar *cv) {
    pthread_cond_destroy(&cv->handle);
    free(cv);
}

void cz_condvar_wait(czCondVar *cv, czMutex *mutex) {
    pthread_cond_wait(&cv->handle, &mutex->handle);
}

void cz_condvar_signal(czCondVar *cv) {
    pthread_cond_signal(&cv->handle);
}

void cz_condvar_broadcast(czCondVar *cv) {
    pthread_cond_broadcast(&cv->handle);
}

#elif defined(CEASY_PLATFORM_WASM)


struct czThread {
    int dummy;
};

struct czMutex {
    int dummy;
};

struct czSemaphore {
    int dummy;
};

struct czCondVar {
    int dummy;
};

czThread *cz_run_thread(void (*function)(void *arg), void *arg) {
    return NULL;
}

void cz_wait_for_thread(czThread *thread) { }

void cz_sleep_for_ms(long milliseconds) { }

czMutex *cz_mutex_create() { 
    return NULL;
}

void cz_mutex_destroy(czMutex *mutex) { }

void cz_mutex_lock(czMutex *mutex) { }

void cz_mutex_unlock(czMutex *mutex) { }

czSemaphore *cz_semaphore_create(int initial) {
    return NULL;
}

void cz_semaphore_destroy(czSemaphore *semaphore) { }

void cz_semaphore_signal(czSemaphore *semaphore) { }

void cz_semaphore_wait(czSemaphore *semaphore) { }

czCondVar *cz_condvar_create() {
    return NULL;
}

void cz_condvar_destroy(czCondVar *cv) { }

void cz_condvar_wait(czCondVar *cv, czMutex *mutex) { }

void cz_condvar_signal(czCondVar *cv) { }

void cz_condvar_broadcast(czCondVar *cv) { }

#endif // CEASY_PLATFORM_WASM

#ifdef CEASY_PLATFORM_WINDOWS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlwapi.h> 

bool cz_get_file_modified_time(long *time, const char *path) {
    path = cz_fix_path(path);

    if (time == NULL || path == NULL) {
        return false; // Invalid arguments
    }

    HANDLE file_handle = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file_handle == INVALID_HANDLE_VALUE) {
        return false; // Failed to open file
    }

    FILETIME ft_write;
    if (!GetFileTime(file_handle, NULL, NULL, &ft_write)) {
        CloseHandle(file_handle);
        return false; // Failed to get file time
    }

    CloseHandle(file_handle);

    // Convert FILETIME to Unix time
    ULARGE_INTEGER ull;
    ull.LowPart = ft_write.dwLowDateTime;
    ull.HighPart = ft_write.dwHighDateTime;

    // Windows FILETIME is in 100-nanosecond intervals since January 1, 1601 (UTC)
    // Unix time is seconds since January 1, 1970 (UTC)
    const long long WINDOWS_TO_UNIX_EPOCH_DIFF = 11644473600LL; // Seconds between epochs
    *time = (long)(ull.QuadPart / 10000000ULL - WINDOWS_TO_UNIX_EPOCH_DIFF);

    return true;
}

bool cz_get_file_size(long *size, const char *path) {
    path = cz_fix_path(path);

    if (size == NULL || path == NULL) {
        return false; // Invalid arguments
    }

    HANDLE file_handle = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file_handle == INVALID_HANDLE_VALUE) {
        return false; // Failed to open file
    }

    LARGE_INTEGER file_size;
    if (!GetFileSizeEx(file_handle, &file_size)) {
        CloseHandle(file_handle);
        return false; // Failed to get file size
    }

    CloseHandle(file_handle);

    // Convert file size to long (may truncate if file is larger than LONG_MAX)
    *size = (long)file_size.QuadPart;
    return true;
}

// Global variables to store the initial timestamp and frequency
static LARGE_INTEGER _cz_start_time;
static LARGE_INTEGER _cz_frequency;

void cz_init_timer() {
    QueryPerformanceFrequency(&_cz_frequency); // Get the frequency of the performance counter
    QueryPerformanceCounter(&_cz_start_time); // Get the current time as the start time
}

double cz_seconds_since_init() {
    LARGE_INTEGER current_time;
    QueryPerformanceCounter(&current_time); // Get the current time

    // Calculate the elapsed time in seconds
    double elapsed = (double)(current_time.QuadPart - _cz_start_time.QuadPart) / _cz_frequency.QuadPart;
    return elapsed;
}

struct czThread {
    HANDLE handle;
};

struct czMutex {
    HANDLE handle;
};

struct czSemaphore {
    HANDLE handle;
};

struct czCondVar {
    CONDITION_VARIABLE handle;
};

struct czCondVar_Mutex {
    HANDLE handle;
};

typedef struct {
    void (*fn)(void*);
    void *arg;
} ThreadStart;

static DWORD WINAPI thread_entry(LPVOID param) {
    ThreadStart *start = param;
    start->fn(start->arg);
    free(start);
    return 0;
}

czThread *cz_run_thread(void (*function)(void *arg), void *arg) {
    czThread *t = malloc(sizeof(czThread));
    ThreadStart *start = malloc(sizeof(ThreadStart));
    start->fn = function;
    start->arg = arg;
    t->handle = CreateThread(NULL, 0, thread_entry, start, 0, NULL);
    return t;
}

void cz_wait_for_thread(czThread *thread) {
    WaitForSingleObject(thread->handle, INFINITE);
    CloseHandle(thread->handle);
    free(thread);
}

void cz_sleep_for_ms(long milliseconds) {
    Sleep(milliseconds);
}

czMutex *cz_mutex_create() {
    czMutex *m = malloc(sizeof(czMutex));
    m->handle = CreateMutex(NULL, FALSE, NULL);
    return m;
}

void cz_mutex_destroy(czMutex *mutex) {
    CloseHandle(mutex->handle);
    free(mutex);
}

void cz_mutex_lock(czMutex *mutex) {
    WaitForSingleObject(mutex->handle, INFINITE);
}

void cz_mutex_unlock(czMutex *mutex) {
    ReleaseMutex(mutex->handle);
}

czSemaphore *cz_semaphore_create(int initial) {
    czSemaphore *s = malloc(sizeof(czSemaphore));
    s->handle = CreateSemaphore(NULL, initial, LONG_MAX, NULL);
    return s;
}

void cz_semaphore_destroy(czSemaphore *semaphore) {
    CloseHandle(semaphore->handle);
    free(semaphore);
}

void cz_semaphore_signal(czSemaphore *semaphore) {
    ReleaseSemaphore(semaphore->handle, 1, NULL);
}

void cz_semaphore_wait(czSemaphore *semaphore) {
    WaitForSingleObject(semaphore->handle, INFINITE);
}

czCondVar *cz_condvar_create() {
    czCondVar *cv = malloc(sizeof(czCondVar));
    InitializeConditionVariable(&cv->handle);
    return cv;
}

void cz_condvar_destroy(czCondVar *cv) {
    free(cv); // No explicit destruction for Windows condition variables
}

void cz_condvar_wait(czCondVar *cv, czMutex *mutex) {
    SleepConditionVariableCS(&cv->handle, (CRITICAL_SECTION*)mutex->handle, INFINITE);
}

void cz_condvar_signal(czCondVar *cv) {
    WakeConditionVariable(&cv->handle);
}

void cz_condvar_broadcast(czCondVar *cv) {
    WakeAllConditionVariable(&cv->handle);
}

#endif // CEASY_PLATFORM_WINDOWS

void cz_thread_yield(void) {
#if defined(CEASY_PLATFORM_WINDOWS)
    if (!SwitchToThread()) {
        Sleep(0); // Fallback if SwitchToThread fails
    }
#elif defined(CEASY_PLATFORM_POSIX)
    sched_yield();
#endif
}

bool cz_make_directory(const char *path, bool recursive) {
#ifdef CEASY_PLATFORM_WASM
    return false;
#else
    if (!recursive) {
#ifdef CEASY_PLATFORM_WINDOWS
        return CreateDirectoryA(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
#elif defined(CEASY_PLATFORM_POSIX)
        return mkdir(path, 0755) == 0 || errno == EEXIST;
#endif
    }

    // Recursive directory creation:
    // Copy path so we can modify it safely
    char temp[4096];
    strncpy(temp, path, sizeof(temp));
    temp[sizeof(temp) - 1] = '\0';

#ifdef CEASY_PLATFORM_WINDOWS
    const char sep = '\\';
#else
    const char sep = '/';
#endif

    // For absolute paths, skip initial separator(s)
    char *p = temp;

    // If Windows drive letter, skip "C:\"
#ifdef CEASY_PLATFORM_WINDOWS
    if (strlen(temp) > 1 && temp[1] == ':') {
        p += 2;  // skip "C:"
        if (*p == sep || *p == '/') p++;
    }
#else
    if (*p == sep) p++;  // skip initial slash for absolute paths on POSIX
#endif

    // Iterate over each separator in the path and create directories incrementally
    for (; *p; p++) {
        if (*p == sep || *p == '/') {
            *p = '\0';  // temporarily terminate string

#ifdef CEASY_PLATFORM_WINDOWS
            if (!CreateDirectoryA(temp, NULL)) {
                DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) return false;
            }
#else
            if (mkdir(temp, 0755) != 0 && errno != EEXIST) {
                return false;
            }
#endif
            *p = sep;  // restore separator
        }
    }

    // Create the final directory itself
#ifdef CEASY_PLATFORM_WINDOWS
    return CreateDirectoryA(temp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
#else
    return mkdir(temp, 0755) == 0 || errno == EEXIST;
#endif
#endif // WASM
}

bool cz_copy_file(const char *dst, const char *src) {
#ifdef CEASY_PLATFORM_WINDOWS
    // FALSE = fail if dst exists, TRUE = overwrite
    return CopyFileA(src, dst, FALSE) != 0;
#elif defined(CEASY_PLATFORM_POSIX)
    FILE *src_file = fopen(src, "rb");
    if (!src_file) return false;

    FILE *dst_file = fopen(dst, "wb");
    if (!dst_file) {
        fclose(src_file);
        return false;
    }

    char buffer[8192];
    size_t n;
    bool success = true;

    while ((n = fread(buffer, 1, sizeof(buffer), src_file)) > 0) {
        if (fwrite(buffer, 1, n, dst_file) != n) {
            success = false;
            break;
        }
    }

    fclose(src_file);
    fclose(dst_file);

    return success;
#elif defined(CEASY_PLATFORM_WASM)
    return false;
#endif
}

static bool cz_copy_directory_recursive(const char *dst, const char *src);

bool cz_copy_directory(const char *dst, const char *src) {
    // Create destination directory first
    if (!cz_make_directory(dst, false)) {
        return false;
    }
    return cz_copy_directory_recursive(dst, src);
}

#ifdef CEASY_PLATFORM_WINDOWS

static bool cz_copy_directory_recursive(const char *dst, const char *src) {
    WIN32_FIND_DATAA find_data;
    char search_path[MAX_PATH];
    char src_path[MAX_PATH];
    char dst_path[MAX_PATH];

    snprintf(search_path, MAX_PATH, "%s\\*", src);

    HANDLE hFind = FindFirstFileA(search_path, &find_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool success = true;

    do {
        const char *name = find_data.cFileName;

        // Skip . and ..
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        snprintf(src_path, MAX_PATH, "%s\\%s", src, name);
        snprintf(dst_path, MAX_PATH, "%s\\%s", dst, name);

        if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!cz_make_directory(dst_path)) {
                success = false;
                break;
            }
            if (!cz_copy_directory_recursive(dst_path, src_path)) {
                success = false;
                break;
            }
        } else {
            if (!cz_copy_file(dst_path, src_path)) {
                success = false;
                break;
            }
        }
    } while (FindNextFileA(hFind, &find_data));

    FindClose(hFind);
    return success;
}

#elif defined(CEASY_PLATFORM_POSIX)

static bool cz_copy_directory_recursive(const char *dst, const char *src) {
    DIR *dir = opendir(src);
    if (!dir) return false;

    struct dirent *entry;
    char src_path[4096];
    char dst_path[4096];
    bool success = true;

    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;

        // Skip . and ..
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        snprintf(src_path, sizeof(src_path), "%s/%s", src, name);
        snprintf(dst_path, sizeof(dst_path), "%s/%s", dst, name);

        struct stat st;
        if (stat(src_path, &st) != 0) {
            success = false;
            break;
        }

        if (S_ISDIR(st.st_mode)) {
            if (!cz_make_directory(dst_path, false)) {
                success = false;
                break;
            }
            if (!cz_copy_directory_recursive(dst_path, src_path)) {
                success = false;
                break;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (!cz_copy_file(dst_path, src_path)) {
                success = false;
                break;
            }
        }
        // Could handle symlinks, special files here if desired
    }

    closedir(dir);
    return success;
}

#elif defined(CEASY_PLATFORM_WASM)

static bool cz_copy_directory_recursive(const char *dst, const char *src) {
    return false;
}

#endif


static void worker_main(void *arg) {
    czThreadPool *pool = (czThreadPool*) arg;

    while (atomic_load(&pool->running)) {
        unsigned int read = atomic_load(&pool->read_index);
        unsigned int write = atomic_load(&pool->write_index);

        if (read != write) {
            // Claim job
            if (atomic_compare_exchange_weak(&pool->read_index, &read, (read + 1) % CZ_THREAD_POOL_MAX_JOBS)) {
                czCallback job = pool->jobs[read];
                job.function(job.data);
                atomic_fetch_sub(&pool->jobs_remaining, 1);
            }
        } else {
            if (pool->spin) {
                // pause instruction for x86 to reduce contention
                #if defined(__x86_64__) || defined(_M_X64)
                    _mm_pause();
                #endif
            } else {
                // Yield to OS scheduler
                cz_thread_yield();
            }
        }
    }
}

bool cz_thread_pool_init(czThreadPool *pool, int thread_count) {
    pool->thread_count = thread_count;

    atomic_store(&pool->write_index, 0);
    atomic_store(&pool->read_index, 0);
    atomic_store(&pool->jobs_remaining, 0);
    atomic_store(&pool->running, true);

    for (int i = 0; i < thread_count; i++) {
        pool->threads[i] = cz_run_thread(worker_main, pool);
        if (!pool->threads[i]) {
            pool->running = false;
            return false;
        }
    }
    return true;
}

void cz_thread_pool_submit(czThreadPool *pool, czCallbackFunction func, void *data) {
    unsigned write = atomic_load(&pool->write_index);
    unsigned next_write = (write + 1) % CZ_THREAD_POOL_MAX_JOBS;

    // Wait for space if full (lockless but blocking producer)
    while (next_write == atomic_load(&pool->read_index)) {
        cz_thread_yield();
    }

    pool->jobs[write].function = func;
    pool->jobs[write].data = data;
    atomic_store(&pool->write_index, next_write);
    atomic_fetch_add(&pool->jobs_remaining, 1);
}

void cz_thread_pool_wait(czThreadPool *pool) {
    while (atomic_load(&pool->jobs_remaining) > 0) {
        cz_thread_yield();
    }
}

void cz_thread_pool_deinit(czThreadPool *pool) {
    atomic_store(&pool->running, false);
    for (int i = 0; i < pool->thread_count; i++) {
        cz_wait_for_thread(pool->threads[i]);
    }
}

typedef struct czParallelForTask {
    void (*func)(u64 index, void *user);
    u64 start;
    u64 end;
    void *user;
} czParallelForTask;

static void cz_parallel_for_worker(void *arg) {
    czParallelForTask *task = (czParallelForTask*) arg;
    for (u64 i = task->start; i < task->end; i++) {
        task->func(i, task->user);
    }
}

void cz_parallel_for(czThreadPool *pool,
                     u64 lower,
                     u64 upper,
                     void *user,
                     void (*func)(u64 index, void *user)) {
    upper += 1; // Make it inclusive

    if (lower >= upper) return;  // handle empty range case

    u64 count = upper - lower;
    u64 threads = pool->thread_count;
    if (count < threads) threads = count; // don't create more jobs than items

    u64 chunk_size = count / threads;
    u64 remainder = count % threads;

    // Local storage for tasks (one per chunk)
    czParallelForTask *tasks = cz_arena_push_array(cz_temp(), czParallelForTask, threads);

    u64 start = lower;
    for (u64 t = 0; t < threads; t++) {
        u64 extra = (t < remainder) ? 1 : 0; // distribute remainder evenly
        u64 end = start + chunk_size + extra;

        tasks[t].func = func;
        tasks[t].start = start;
        tasks[t].end = end;
        tasks[t].user = user;

        cz_thread_pool_submit(pool, cz_parallel_for_worker, &tasks[t]);
        start = end;
    }

    cz_thread_pool_wait(pool);
}


bool cz_delete_file(const char *path) {
#ifdef CEASY_PLATFORM_WINDOWS
    // DeleteFileA returns nonzero on success
    return DeleteFileA(path) != 0;
#elif defined(CEASY_PLATFORM_POSIX)
    // unlink returns 0 on success
    return unlink(path) == 0;
#elif defined(CEASY_PLATFORM_WASM)
    return false;
#endif
}

// Forward declaration for recursive helper
static bool cz_delete_directory_recursive(const char *path);

bool cz_delete_directory(const char *path, bool recursive) {
#ifdef CEASY_PLATFORM_WINDOWS
    if (!recursive) {
        // RemoveDirectoryA removes empty directories only
        return RemoveDirectoryA(path) != 0;
    } else {
        return cz_delete_directory_recursive(path);
    }
#elif defined(CEASY_PLATFORM_POSIX)
    if (!recursive) {
        return rmdir(path) == 0;
    } else {
        return cz_delete_directory_recursive(path);
    }
#elif defined(CEASY_PLATFORM_WASM)
    return false;
#endif
}

#ifdef CEASY_PLATFORM_WINDOWS

static bool cz_delete_directory_recursive(const char *path) {
    WIN32_FIND_DATAA find_data;
    char search_path[MAX_PATH];
    char full_path[MAX_PATH];

    snprintf(search_path, MAX_PATH, "%s\\*", path);

    HANDLE hFind = FindFirstFileA(search_path, &find_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        // Could be empty or inaccessible directory
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_NO_MORE_FILES;
    }

    bool success = true;

    do {
        const char *name = find_data.cFileName;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        snprintf(full_path, MAX_PATH, "%s\\%s", path, name);

        if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!cz_delete_directory_recursive(full_path)) {
                success = false;
                break;
            }
            if (!RemoveDirectoryA(full_path)) {
                success = false;
                break;
            }
        } else {
            // Remove read-only attribute if set
            if (find_data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) {
                SetFileAttributesA(full_path, find_data.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
            }
            if (!DeleteFileA(full_path)) {
                success = false;
                break;
            }
        }
    } while (FindNextFileA(hFind, &find_data));

    FindClose(hFind);

    if (success) {
        success = RemoveDirectoryA(path) != 0;
    }

    return success;
}

#elif defined(CEASY_PLATFORM_POSIX)

#include <sys/types.h>

static bool cz_delete_directory_recursive(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) {
        return false;
    }

    struct dirent *entry;
    char full_path[4096];
    bool success = true;

    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;

        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        snprintf(full_path, sizeof(full_path), "%s/%s", path, name);

        struct stat st;
        if (lstat(full_path, &st) != 0) {
            success = false;
            break;
        }

        if (S_ISDIR(st.st_mode)) {
            if (!cz_delete_directory_recursive(full_path)) {
                success = false;
                break;
            }
            if (rmdir(full_path) != 0) {
                success = false;
                break;
            }
        } else {
            if (unlink(full_path) != 0) {
                success = false;
                break;
            }
        }
    }

    closedir(dir);

    if (success) {
        if (rmdir(path) != 0) {
            success = false;
        }
    }

    return success;
}

bool cz_read_directory(czStringList *files, czStringList *directories, const char *path, bool recursive) {
    path = cz_fix_path(path);

#ifdef CEASY_PLATFORM_WINDOWS
    WIN32_FIND_DATAA find_data;
    char search_path[MAX_PATH];
    snprintf(search_path, MAX_PATH, "%s\\*", path);

    HANDLE hFind = FindFirstFileA(search_path, &find_data);
    if (hFind == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool success = true;
    do {
        const char *name = find_data.cFileName;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        char full_path[MAX_PATH];
        int full_path_count = snprintf(full_path, sizeof(full_path), "%s\\%s", path, name);

        if (find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (directories) {
                char *path_dup = cz_arena_copy(directories->arena, full_path, full_path_count + 1, 8);
                cz_append(directories, cz_string(path_dup, full_path_count));
            }

            if (recursive) {
                if (!cz_read_directory(files, directories, full_path, true)) {
                    success = false;
                    break;
                }
            }
        } else {
            if (files) {
                char *path_dup = cz_arena_copy(files->arena, full_path, full_path_count + 1, 8);
                cz_append(files, cz_string(path_dup, full_path_count));
            }
        }
    } while (FindNextFileA(hFind, &find_data));

    FindClose(hFind);
    return success;

#else
    DIR *dir = opendir(path);
    if (!dir) {
        return false;
    }

    bool success = true;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;

        char full_path[4096];
        int full_path_count = snprintf(full_path, sizeof(full_path), "%s/%s", path, name);

        struct stat st;
        if (stat(full_path, &st) != 0) {
            success = false;
            break;
        }

        if (S_ISDIR(st.st_mode)) {
            if (directories) {
                char *path_dup = (char*) cz_arena_copy(directories->arena, full_path, full_path_count + 1, 8);
                cz_append(directories, cz_string(path_dup, full_path_count));
            }

            if (recursive) {
                if (!cz_read_directory(files, directories, full_path, true)) {
                    success = false;
                    break;
                }
            }
        } else if (S_ISREG(st.st_mode)) {
            if (files) {
                char *path_dup = (char*) cz_arena_copy(files->arena, full_path, full_path_count + 1, 8);
                cz_append(files, cz_string(path_dup, full_path_count));
            }
        }
        // TODO: handle symlinks and other types
    }

    closedir(dir);
    return success;
#endif
}

czFileType cz_get_file_type(const char *path) {
    if (!path) return CZ_FILE_TYPE_INVALID;

#ifdef CEASY_PLATFORM_WINDOWS
    // Convert UTF-8 path to wide char
    int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (wlen == 0) return CZ_FILE_TYPE_INVALID;

    wchar_t *wpath = cz_arena_push_array(cz_temp(), wchar_t, wlen);
    if (!wpath) return CZ_FILE_TYPE_INVALID;

    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, wlen);

    DWORD attr = GetFileAttributesW(wpath);

    if (attr == INVALID_FILE_ATTRIBUTES) {
        return CZ_FILE_TYPE_INVALID;
    }

    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
        return CZ_FILE_TYPE_SYMLINK;
    } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        return CZ_FILE_TYPE_DIRECTORY;
    } else {
        return CZ_FILE_TYPE_FILE;
    }

#else
    struct stat st;
    if (lstat(path, &st) != 0) {
        return CZ_FILE_TYPE_INVALID;
    }

    if (S_ISLNK(st.st_mode)) {
        return CZ_FILE_TYPE_SYMLINK;
    } else if (S_ISDIR(st.st_mode)) {
        return CZ_FILE_TYPE_DIRECTORY;
    } else if (S_ISREG(st.st_mode)) {
        return CZ_FILE_TYPE_FILE;
    } else {
        return CZ_FILE_TYPE_INVALID;
    }
#endif
}

#endif
