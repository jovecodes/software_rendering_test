#ifndef CEASY2_H
#define CEASY2_H

#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdatomic.h>

#ifndef CEASY_PLATFORM_WASM
#include <string.h>
#include <stdlib.h>
#endif

// Unsigned types
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

// Signed types
typedef int8_t  s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

// Floating-point types
typedef float  f32;
typedef double f64;

// --------------------------------------------------

#if defined(__linux__) || defined(__APPLE__)
#   define CEASY_PLATFORM_POSIX
#endif

#if defined(__WIN32__) || defined(_MSC_VER)
#   define CEASY_PLATFORM_WINDOWS
#endif

#if defined(_MSC_VER)
    #define CEASY_COMPILER_MSVC 1
#elif defined(__clang__)
    #define CEASY_COMPILER_CLANG 1
#elif defined(__GNUC__)
    #define CEASY_COMPILER_GCC 1
#else
    #error Unknown compiler — please define CEASY_COMPILER_MSVC, CEASY_COMPILER_CLANG, or CEASY_COMPILER_GCC.
#endif

#ifdef CEASY_PLATFORM_WASM
    #define assert(expr) ((void) (expr))
#endif

#if CEASY_COMPILER_MSVC
# define ALIGN_OF(T) __alignof(T)
#elif CEASY_COMPILER_CLANG
# define ALIGN_OF(T) __alignof(T)
#elif CEASY_COMPILER_GCC
# define ALIGN_OF(T) __alignof__(T)
#else
# error ALIGN_OF not defined for this compiler.
#endif

#ifndef KB
    #define KB(x) (x*1024ull)
    #define MB(x) ((KB(x))*1024ull)
    #define GB(x) ((MB(x))*1024ull)
#endif

#ifndef MAX
    #define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

#ifndef MIN
    #define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

// Get length of statically sized array.
#ifndef ARRAY_COUNT
    #define ARRAY_COUNT(array) (sizeof(array) / sizeof(*(array)))
#endif

// NOTE: MSVC C++ compiler does not support compound literals (C99 feature)
// Plain structures in C++ (without constructors) can be initialized with { }
// This is called aggregate initialization (C++11 feature)
#if defined(__cplusplus)
#define CLITERAL(type)      type
#else
#define CLITERAL(type)      (type)
#endif

// --------------------------------------------------

typedef struct czThread czThread;

czThread *cz_run_thread(void (*function)(void *arg), void *arg);
void cz_wait_for_thread(czThread *thread);
void cz_sleep_for_ms(long milliseconds);
void cz_thread_yield();

// --------------------------------------------------

typedef struct czMutex czMutex;

czMutex *cz_mutex_create();
void cz_mutex_destroy(czMutex *mutex);
void cz_mutex_lock(czMutex *mutex);
void cz_mutex_unlock(czMutex *mutex);

// --------------------------------------------------

typedef struct czSemaphore czSemaphore;

czSemaphore *cz_semaphore_create(int initial);
void cz_semaphore_destroy(czSemaphore *semaphore);

void cz_semaphore_signal(czSemaphore *semaphore);
void cz_semaphore_wait(czSemaphore *semaphore);

// --------------------------------------------------

typedef struct czCondVar czCondVar;

czCondVar *cz_condvar_create();
void cz_condvar_destroy(czCondVar *cv);
void cz_condvar_wait(czCondVar *cv, czMutex *mutex);
void cz_condvar_signal(czCondVar *cv);
void cz_condvar_broadcast(czCondVar *cv);


// --------------------------------------------------

size_t cz_os_page_size();
void *cz_os_reserve_memory(size_t size);
bool cz_os_commit_memory(void *ptr, size_t size);
void cz_os_uncommit_memory(void *ptr, size_t size);
bool cz_os_release_memory(void *ptr, size_t size);

// --------------------------------------------------

typedef struct czArena {
    void *memory;
    size_t committed;
    size_t reserved;
    size_t pos;

    czMutex *mutex; // Leave as null to not make it thread-safe.
} czArena;

typedef struct czTemp {
  czArena *arena;
  u64 pos;
} czTemp;

czArena *cz_arena_create_with(size_t capacity);
czArena *cz_arena_create();
void cz_arena_destroy(czArena *arena);

void *cz_arena_push(czArena *arena, u64 size, u64 align);
void *cz_arena_push_uninit(czArena *arena, u64 size, u64 align);

void *cz_arena_copy(czArena *arena, void *mem, u64 bytes, u64 align);

u64 cz_arena_pos(czArena *arena);

void cz_arena_pop(czArena *arena, u64 size);
void cz_arena_pop_to(czArena *arena, u64 pos);

void cz_arena_reset(czArena *arena);

czTemp cz_temp_begin(czArena *arena);
void cz_temp_end(czTemp temp);

// A thread-local arena for temporary allocations.
czArena *cz_temp();
void cz_temp_reset();

// A non-thread-local arena for permanent allocations.
czArena *cz_perm();


#define cz_arena_push_array_no_zero_aligned(arena, Type, count, align) \
    (Type *)cz_arena_push((arena), sizeof(Type)*(count), (align))

#define cz_arena_push_array_aligned(arena, Type, count, align) \
    (Type *)memset(cz_arena_push_array_no_zero_aligned(arena, Type, count, align), 0, sizeof(Type)*(count))

#define cz_arena_push_array_no_zero(arena, Type, count) \
    cz_arena_push_array_no_zero_aligned(arena, Type, count, MAX(8, ALIGN_OF(Type)))

#define cz_arena_push_array(arena, Type, count) \
    cz_arena_push_array_aligned(arena, Type, count, MAX(8, ALIGN_OF(Type)))

#define cz_arena_push_struct(arena, Type) \
    cz_arena_push_array(arena, Type, 1)

#define cz_arena_bootstrap(arena, Type) \
    (*cz_arena_push_struct(arena, Type) = CLITERAL(Type){.arena = arena})

// --------------------------------------------------

// Stolen from Tsoding's nob: https://github.com/tsoding/nob.h/blob/main/nob.h

#ifdef __cplusplus
    #define cz_cast_void(type) (decltype(type))
#else
    // C is less stringent on types so void* casts don't require a cast.
    #define cz_cast_void(type) 
#endif

#define cz_da_init(da, Arena, initial_capacity) \
    do {                                        \
        (da)->arena = Arena;                    \
        cz_reserve(da, initial_capacity);       \
    } while (0)

// TODO: we could check if the array was the last allocation on the array and if it was we can just allocate more memory,
// skipping the copy step.
#define cz_reserve(da, expected_capacity)                                                         \
    do {                                                                                          \
        assert((da)->arena && "Dynamic Array's Arena is null");                                   \
        if ((expected_capacity) > (da)->capacity) {                                               \
            size_t old_capacity = (da)->capacity;                                                 \
            size_t align = ALIGN_OF(*(da)->items);                                                \
            size_t elem_size = sizeof(*(da)->items);                                              \
                                                                                                  \
            if ((da)->capacity == 0) {                                                            \
                (da)->capacity = expected_capacity;                                               \
            }                                                                                     \
            while ((expected_capacity) > (da)->capacity) {                                        \
                (da)->capacity *= 2;                                                              \
            }                                                                                     \
                                                                                                  \
            void *mem = cz_arena_push_uninit((da)->arena, (da)->capacity * elem_size, align);     \
            size_t allocated = ((da)->capacity - old_capacity) * elem_size;                       \
                                                                                                  \
            memcpy(mem, (da)->items, old_capacity * sizeof(*(da)->items));                        \
            memset((char*) mem + (old_capacity * elem_size), 0, allocated);                       \
            (da)->items = cz_cast_void((da)->items) mem;                                          \
        }                                                                                         \
    } while (0)

#define cz_append(da, item)                                                    \
    do {                                                                       \
        assert((da)->capacity > 0 && "Must call cz_da_init before cz_append"); \
        cz_reserve((da), (da)->count + 1);                                     \
        (da)->items[(da)->count++] = (item);                                   \
    } while (0)

#define cz_append_many(da, new_items, new_items_count)                                          \
    do {                                                                                        \
        cz_reserve((da), (da)->count + (new_items_count));                                      \
        memcpy((da)->items + (da)->count, (new_items), (new_items_count)*sizeof(*(da)->items)); \
        (da)->count += (new_items_count);                                                       \
    } while (0)

#define cz_pop(da) (assert((da)->count != 0), (da)->items[--(da)->count])

#define cz_swap_pop(da, i)                           \
    do {                                             \
        size_t j = (i);                              \
        assert(j < (da)->count);                     \
        (da)->items[j] = (da)->items[--(da)->count]; \
    } while(0)

#define cz_da_last(da) (da)->items[(assert((da)->count > 0), (da)->count-1)]

#define cz_binary_search(index, da, x)              \
    do {                                            \
        u64 low = 0;                                \
        u64 high = (da)->count - 1;                 \
                                                    \
        while (low < high) {                        \
            u64 mid = low + (high - low) / 2;       \
                                                    \
            if ((da)->items[mid] == x) {            \
                *index = mid;                       \
                break;                              \
            } else if ((da)->items[mid] < x) {      \
                low = mid + 1;                      \
            } else {                                \
                high = mid - 1;                     \
            }                                       \
        }                                           \
        *index = -1;                                \
    } while (0)

// --------------------------------------------------

typedef struct czString {
    char *items;
    u64 count;
} czString;

typedef struct czStringList {
    czString *items;
    u64 count;
    u64 capacity;
    czArena *arena;
} czStringList;

#define CZ_STR_ARG(sv) ((int) (sv).count), (sv).items
#define cz_str_lit(S)  cz_string((char*)("" S ""), sizeof(S) - 1)

czString cz_string(char *items, u64 count);
czString cz_string_from_cstr(char *cstr);

czString cz_sprintv(czArena *arena, const char *fmt, va_list args);
czString cz_sprint(czArena *arena, const char *fmt, ...);

czString cz_string_cat(czArena *arena, czString a, czString b);

// Set count to -1 to get the entire string.
czString cz_substr(czString string, u64 start, s64 count);

czString cz_string_chop(czString string, u64 amount); // Chops the end off by amount bytes
czString cz_string_skip(czString string, u64 amount); // Skips the first amount bytes

czString cz_string_skip_to(czString string, char character);       // 'foo.other/baz.c' -> 'other/baz.c'
czString cz_string_skip_to_last(czString string, char character);  // 'foo.other/baz.c' -> 'c'

czString cz_string_chop_to(czString string, char character);       // 'foo.other/baz.c' -> 'foo.other/baz'
czString cz_string_chop_to_first(czString string, char character); // 'foo.other/baz.c' -> 'foo'

czString cz_string_skip_whitespace(czString string);
czString cz_string_chop_whitespace(czString string);

// '123 hello' -> ' hello', number = 123
// Sets number to 0 when no number can be found.
czString cz_string_skip_s64(czString string, s64 *number);

bool cz_string_starts_with(czString string, czString prefix);
bool cz_string_ends_with(czString string, czString suffix);

// Find first occurrence of needle in haystack, return index or -1 if not found
s64 cz_string_find(czString haystack, czString needle);
s64 cz_string_find_reverse(czString haystack, czString needle);

// Check if two strings are exactly equal
bool cz_string_matches(czString a, czString b);
#define cz_string_matches_lit(a, b) cz_string_matches(a, cz_str_lit(b))

// Replace all occurrences of 'needle' with 'replacement', allocating in arena
czString cz_string_replace(czArena *arena, czString string, czString needle, czString replacement);
#define cz_string_replace_lit(arena, string, needle, replacement) cz_string_replace(arena, string, cz_str_lit(needle), cz_str_lit(replacement))

czStringList cz_string_split(czArena *arena, czString string, czString delim);

czString cz_string_alloc(czArena *arena, size_t count);

// --------------------------------------------------

typedef struct czStringBuilder {
    char *items;
    u64 count;
    u64 capacity;
    czArena *arena;

    czString delimiter;     // A string that is put between each string added.
    bool prefix_delimiter;  // Puts an extra delimiter at the beginning of the string.
    bool postfix_delimiter; // Puts an extra delimiter at the end of the string.
} czStringBuilder;

void cz_string_builder_init(czStringBuilder *sb, czArena *arena, u64 initial_capacity);

void cz_string_builder_append(czStringBuilder *sb, czString string);
#define cz_string_builder_append_lit(sb, lit) cz_string_builder_append(sb, cz_str_lit(lit))

void cz_string_builder_reset(czStringBuilder *sb);

// Returns the length of the string appended
u64 cz_bprintv(czStringBuilder *sb, const char *fmt, va_list args);
u64 cz_bprint(czStringBuilder *sb, const char *fmt, ...);

czString cz_build_string(czStringBuilder *sb);

// --------------------------------------------------

typedef enum czLogSeverity {
    CZ_INFO,
    CZ_WARNING,
    CZ_ERROR,
    CZ_NO_LOGGING,
} czLogSeverity;

#ifndef CZ_LOG_LEVEL
    #define CZ_LOG_LEVEL CZ_INFO
#endif

void cz_log(czLogSeverity severity, const char *fmt, ...);

// --------------------------------------------------

bool cz_read_entire_file(czString *result, czArena *arena, const char *path);
bool cz_write_entire_file(const char *path, czString contents);
bool cz_get_file_modified_time(long *time, const char *path);
bool cz_get_file_size(long *size, const char *path);

typedef enum {
    CZ_FILE_TYPE_INVALID,
    CZ_FILE_TYPE_FILE,
    CZ_FILE_TYPE_DIRECTORY,
    CZ_FILE_TYPE_SYMLINK,
} czFileType;

czFileType cz_get_file_type(const char *path);

bool cz_copy_file(const char *dst, const char *src);
bool cz_copy_directory(const char *dst, const char *src); // Recursively copies the directory

bool cz_make_directory(const char *path, bool recursive);

bool cz_delete_file(const char *path);
bool cz_delete_directory(const char *path, bool recursive);

bool cz_read_directory(czStringList *files, czStringList *directories, const char *path, bool recursive);

// --------------------------------------------------

void cz_init_timer();
double cz_seconds_since_init();

// --------------------------------------------------

#ifndef CZ_THREAD_POOL_MAX_JOBS
#define CZ_THREAD_POOL_MAX_JOBS 256
#endif

#ifndef CZ_THREAD_POOL_MAX_THREADS
#define CZ_THREAD_POOL_MAX_THREADS 32
#endif

typedef void (*czCallbackFunction)(void *data);

typedef struct czCallback {
    czCallbackFunction function;
    void *data;
} czCallback;

typedef struct czThreadPool {
    czCallback jobs[CZ_THREAD_POOL_MAX_JOBS];
    atomic_uint write_index;
    atomic_uint read_index;
    atomic_int jobs_remaining;
    czThread *threads[CZ_THREAD_POOL_MAX_THREADS];
    int thread_count;
    atomic_bool running;

    bool spin; // Use a spin lock instead of cz_thread_yield
} czThreadPool;

bool cz_thread_pool_init(czThreadPool *pool, int thread_count);
void cz_thread_pool_deinit(czThreadPool *pool);
void cz_thread_pool_submit(czThreadPool *pool, czCallbackFunction func, void *data);
void cz_thread_pool_wait(czThreadPool *pool);

// Iterates from lower..upper (inclusive)
void cz_parallel_for(czThreadPool *pool,
                     u64 lower,
                     u64 upper,
                     void *user,
                     void (*func)(u64 index, void *user));

#endif // CEASY2_H
