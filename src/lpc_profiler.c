/*--------------------------------------------------------------------------
 * LPC profiler.
 *
 * The profiler stores program and function names together with the program
 * id. It never retains a program or object merely for profiling.
 *--------------------------------------------------------------------------
 */

#include "driver.h"
#include "typedefs.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lpc_profiler.h"

#include "array.h"
#include "closure.h"
#include "coroutine.h"
#include "exec.h"
#include "gcollect.h"
#include "instrs.h"
#include "interpret.h"
#include "mapping.h"
#include "mstrings.h"
#include "object.h"
#include "simulate.h"
#include "swap.h"
#ifdef USE_PYTHON
#include "pkg-python.h"
#endif
#include "stdstrings.h"
#include "svalue.h"
#include "xalloc.h"
#include "i-current_object.h"

enum profiler_kind
{
    PROFILER_LFUN,
    PROFILER_COROUTINE,
    PROFILER_LAMBDA,
    PROFILER_EFUN,
    PROFILER_SEFUN
};

typedef struct profiler_frame_s profiler_frame_t;
typedef struct profiler_stack_s profiler_stack_t;
typedef struct profiler_identity_s profiler_identity_t;
typedef struct function_target_s function_target_t;
typedef struct function_result_s function_result_t;

#define DEFAULT_MAX_DEPTH (MAX_TRACE < 64 ? MAX_TRACE : 64)

struct profiler_frame_s
{
    profiler_frame_t *hash_next;
    profiler_frame_t *all_next;
    string_t *program;
    string_t *function;
    p_uint self_samples;
    p_uint total_samples;
    uint32_t hash;
    int32 program_id;
    unsigned char kind;
};

struct profiler_stack_s
{
    profiler_stack_t *hash_next;
    profiler_stack_t *all_next;
    p_uint samples;
    uint32_t hash;
    unsigned short depth;
    profiler_frame_t *frames[];
};

struct profiler_identity_s
{
    string_t *program;
    string_t *function;
    const char *efun_name;
    profiler_frame_t **efun_cache;
    int32 program_id;
    unsigned char kind;
};

Bool lpc_profiler_sampling_active = MY_FALSE;
Bool lpc_profiler_functions_active = MY_FALSE;
Bool lpc_profiler_signal_available = MY_FALSE;

static Bool profiler_has_mode = MY_FALSE;
static Bool profiler_function_mode = MY_FALSE;
static mp_int profiler_interval = 10000;
static mp_int profiler_max_depth = DEFAULT_MAX_DEPTH;
static mp_int profiler_max_stacks = 4096;
static p_uint profiler_samples = 0;
static p_uint profiler_dropped_samples = 0;
static uint64_t profiler_elapsed_ns = 0;
static uint64_t profiler_started_ns = 0;

static profiler_frame_t **frame_table = NULL;
static size_t frame_table_size = 0;
static profiler_frame_t *all_frames = NULL;
static profiler_frame_t *efun_frames[LAST_INSTRUCTION_CODE + 1];
#ifdef USE_PYTHON
static profiler_frame_t *python_efun_frames[PYTHON_EFUN_TABLE_SIZE];
#endif

static profiler_stack_t **stack_table = NULL;
static size_t stack_table_size = 0;
static size_t stack_count = 0;
static profiler_stack_t *all_stacks = NULL;

#define FUNCTION_CACHE_SIZE 256

enum function_frame_state
{
    FUNCTION_FRAME_UNUSED,
    FUNCTION_FRAME_PENDING,
    FUNCTION_FRAME_RUNNING,
    FUNCTION_FRAME_IGNORED
};

typedef lpc_profiler_frame_state_t function_shadow_t;

typedef struct function_cache_s
{
    bytecode_p funstart;
    int32 program_id;
    int target;
    unsigned int generation;
} function_cache_t;

struct function_target_s
{
    string_t *program;
    string_t *function;
};

struct function_result_s
{
    function_result_t *next;
    uint64_t calls;
    uint64_t inclusive_ns;
    uint64_t exclusive_ns;
    int target;
    int32 program_id;
    unsigned int active;
    unsigned char kind;
};

static function_shadow_t function_shadow[MAX_TRACE + 2];
static function_cache_t function_cache[FUNCTION_CACHE_SIZE];
static function_target_t *function_targets = NULL;
static size_t function_target_count = 0;
static function_result_t *function_results = NULL;
static unsigned int function_generation = 1;

/*-------------------------------------------------------------------------*/
static p_uint
profiler_add (p_uint value, p_uint increment)
/* Add <increment> to <value>, saturating on overflow. */
{
    if (increment > (p_uint)-1 - value)
        return (p_uint)-1;
    return value + increment;
} /* profiler_add() */

/*-------------------------------------------------------------------------*/
static p_int
profiler_number (p_uint value)
/* Return a value suitable for an LPC integer. */
{
    return value > (p_uint)PINT_MAX ? PINT_MAX : (p_int)value;
} /* profiler_number() */

/*-------------------------------------------------------------------------*/
static uint64_t
function_now (void)
/* Return the monotonic clock in nanoseconds. */
{
    struct timespec value;

    if (clock_gettime(CLOCK_MONOTONIC, &value) < 0)
        return 0;
    return (uint64_t)value.tv_sec * UINT64_C(1000000000)
           + (uint64_t)value.tv_nsec;
} /* function_now() */

/*-------------------------------------------------------------------------*/
static uint64_t
function_add (uint64_t value, uint64_t increment)
/* Add two function profiler counters, saturating on overflow. */
{
    return increment > UINT64_MAX - value ? UINT64_MAX : value + increment;
} /* function_add() */

/*-------------------------------------------------------------------------*/
static p_int
function_number (uint64_t value)
/* Return a 64-bit counter suitable for an LPC integer. */
{
    return value > (uint64_t)PINT_MAX ? PINT_MAX : (p_int)value;
} /* function_number() */

/*-------------------------------------------------------------------------*/
static p_uint
current_elapsed (void)
/* Return the accumulated profiler time, including the active interval. */
{
    uint64_t elapsed = profiler_elapsed_ns;

    if (lpc_profiler_functions_active || lpc_profiler_sampling_active)
    {
        uint64_t now = function_now();

        if (now >= profiler_started_ns)
            elapsed = function_add(elapsed, now - profiler_started_ns);
    }
    elapsed /= 1000;
    return elapsed > (uint64_t)(p_uint)-1 ? (p_uint)-1 : (p_uint)elapsed;
} /* current_elapsed() */

/*-------------------------------------------------------------------------*/
static void
start_clock (void)
/* Start a new active elapsed-time interval. */
{
    profiler_started_ns = function_now();
} /* start_clock() */

/*-------------------------------------------------------------------------*/
static void
stop_clock (void)
/* Accumulate and stop the active elapsed-time interval. */
{
    uint64_t now = function_now();

    if (now >= profiler_started_ns)
        profiler_elapsed_ns = function_add(profiler_elapsed_ns,
                                           now - profiler_started_ns);
    profiler_started_ns = 0;
} /* stop_clock() */

/*-------------------------------------------------------------------------*/
static size_t
table_size (mp_int limit)
/* Choose a power-of-two hash size bounded independently of user limits. */
{
    size_t result = 256;
    size_t target = limit > 32768 ? 65536 : (size_t)limit * 2;

    while (result < target)
        result <<= 1;
    return result;
} /* table_size() */

/*-------------------------------------------------------------------------*/
static Bool
prepare_tables (void)
/* Lazily allocate the profiler hash tables. */
{
    size_t size;

    if (!frame_table)
    {
        size = table_size(profiler_max_stacks);
        frame_table = xalloc(size * sizeof(*frame_table));
        if (!frame_table)
            return MY_FALSE;
        memset(frame_table, 0, size * sizeof(*frame_table));
        frame_table_size = size;
    }
    if (!stack_table)
    {
        size = table_size(profiler_max_stacks);
        stack_table = xalloc(size * sizeof(*stack_table));
        if (!stack_table)
            return MY_FALSE;
        memset(stack_table, 0, size * sizeof(*stack_table));
        stack_table_size = size;
    }
    return MY_TRUE;
} /* prepare_tables() */

/*-------------------------------------------------------------------------*/
static void
free_data (void)
/* Release all collected frames and stacks. */
{
    profiler_frame_t *frame;
    profiler_stack_t *stack;

    while ((frame = all_frames) != NULL)
    {
        all_frames = frame->all_next;
        free_mstring(frame->program);
        free_mstring(frame->function);
        xfree(frame);
    }
    while ((stack = all_stacks) != NULL)
    {
        all_stacks = stack->all_next;
        xfree(stack);
    }
    if (frame_table)
        xfree(frame_table);
    if (stack_table)
        xfree(stack_table);
    frame_table = NULL;
    stack_table = NULL;
    frame_table_size = stack_table_size = 0;
    stack_count = 0;
    memset(efun_frames, 0, sizeof(efun_frames));
#ifdef USE_PYTHON
    memset(python_efun_frames, 0, sizeof(python_efun_frames));
#endif
} /* free_data() */

/*-------------------------------------------------------------------------*/
static void
invalidate_function_generation (void)
/* Invalidate profiler state retained outside the shadow stack. */
{
    if (++function_generation == 0)
        function_generation = 1;
} /* invalidate_function_generation() */

/*-------------------------------------------------------------------------*/
static void
free_function_results (void)
/* Release exact function aggregates and invalidate frame/cache state. */
{
    function_result_t *result;

    while ((result = function_results) != NULL)
    {
        function_results = result->next;
        xfree(result);
    }
    memset(function_shadow, 0, sizeof(function_shadow));
    memset(function_cache, 0, sizeof(function_cache));
    invalidate_function_generation();
} /* free_function_results() */

/*-------------------------------------------------------------------------*/
static void
free_function_targets (void)
/* Release the configured chosen-function identities. */
{
    size_t i;

    for (i = 0; i < function_target_count; i++)
    {
        free_mstring(function_targets[i].program);
        free_mstring(function_targets[i].function);
    }
    if (function_targets)
        xfree(function_targets);
    function_targets = NULL;
    function_target_count = 0;
} /* free_function_targets() */

/*-------------------------------------------------------------------------*/
static void
reset_data (void)
/* Clear samples and restart elapsed time if profiling remains active. */
{
    if (profiler_function_mode)
    {
        free_function_results();
        profiler_elapsed_ns = 0;
        if (lpc_profiler_functions_active)
            start_clock();
        else
            profiler_started_ns = 0;
        return;
    }
    free_data();
    profiler_samples = 0;
    profiler_dropped_samples = 0;
    profiler_elapsed_ns = 0;
    if (lpc_profiler_sampling_active)
        start_clock();
    else
        profiler_started_ns = 0;
} /* reset_data() */

/*-------------------------------------------------------------------------*/
static uint32_t
mix_hash (uint32_t hash, uintptr_t value)
/* Mix one pointer-sized or integral value into <hash>. */
{
    hash ^= (uint32_t)value;
#if UINTPTR_MAX > UINT32_MAX
    hash ^= (uint32_t)(value >> 32);
#endif
    hash *= UINT32_C(16777619);
    return hash;
} /* mix_hash() */

/*-------------------------------------------------------------------------*/
static function_result_t *
function_result (int target, int32 program_id, unsigned char kind, Bool create)
/* Find, and optionally create, an aggregate function row. */
{
    function_result_t *result;

    for (result = function_results; result; result = result->next)
        if (result->target == target && result->program_id == program_id
         && result->kind == kind)
            return result;
    if (!create)
        return NULL;
    {
        p_int memory_before = xalloc_used();

        result = xalloc(sizeof(*result));
        if (result)
            used_memory_at_eval_start += xalloc_used() - memory_before;
    }
    if (!result)
        return NULL;
    *result = (function_result_t)
    {
        .next = function_results,
        .target = target,
        .program_id = program_id,
        .kind = kind
    };
    function_results = result;
    return result;
} /* function_result() */

/*-------------------------------------------------------------------------*/
static int
function_target (program_t *prog, bytecode_p funstart)
/* Return the configured target for this lfun, or -1. */
{
    function_cache_t *entry;
    string_t *function;
    uint32_t hash;
    size_t i;

    if (!prog || !funstart || funstart < prog->program
     || funstart >= PROGRAM_END(*prog))
        return -1;
    hash = mix_hash((uint32_t)prog->id_number, (uintptr_t)funstart);
    entry = function_cache + (hash & (FUNCTION_CACHE_SIZE - 1));
    if (entry->generation == function_generation
     && entry->program_id == prog->id_number
     && entry->funstart == funstart)
        return entry->target;
    function = prog->function_headers[FUNCTION_HEADER_INDEX(funstart)].name;
    for (i = 0; i < function_target_count; i++)
        if (function_targets[i].program == prog->name
         && function_targets[i].function == function)
            break;
    entry->generation = function_generation;
    entry->program_id = prog->id_number;
    entry->funstart = funstart;
    entry->target = i < function_target_count ? (int)i : -1;
    return entry->target;
} /* function_target() */

/*-------------------------------------------------------------------------*/
static size_t
function_shadow_index (struct control_stack *frame)
/* Return the parallel shadow-stack index for <frame>. */
{
    return (size_t)(frame - control_stack_start());
} /* function_shadow_index() */

/*-------------------------------------------------------------------------*/
static void
function_resolve_shadow (size_t index, program_t *prog,
                         bytecode_p funstart)
/* Resolve a pending frame while its program is still live. */
{
    function_shadow_t *shadow = function_shadow + index;
    function_result_t *result;
    unsigned char kind;
    int target;

    if (shadow->state != FUNCTION_FRAME_PENDING)
        return;
    shadow->state = FUNCTION_FRAME_RUNNING;
    if (control_stack_start()[index].catch_call)
        return;
    target = function_target(prog, funstart);
    if (target < 0)
        return;
    kind = prog->function_headers[FUNCTION_HEADER_INDEX(funstart)].flags
           & TYPE_MOD_COROUTINE
           ? PROFILER_COROUTINE : PROFILER_LFUN;
    result = function_result(target, prog->id_number, kind, MY_TRUE);
    if (!result)
        return;
    shadow->result = result;
    shadow->recursive = result->active++ != 0;
} /* function_resolve_shadow() */

/*-------------------------------------------------------------------------*/
static uint64_t
function_commit_shadow (size_t index, uint64_t now)
/* Commit the running slice at <index> and return its elapsed time. */
{
    function_shadow_t *shadow = function_shadow + index;
    function_result_t *result = shadow->result;
    uint64_t elapsed;
    uint64_t exclusive;

    if (shadow->state != FUNCTION_FRAME_RUNNING
     && shadow->state != FUNCTION_FRAME_PENDING)
        return 0;
    elapsed = now >= shadow->enter_ns ? now - shadow->enter_ns : 0;
    exclusive = elapsed >= shadow->child_ns ? elapsed - shadow->child_ns : 0;
    if (result)
    {
        if (result->active)
            result->active--;
        if (!shadow->recursive)
            result->inclusive_ns = function_add(result->inclusive_ns, elapsed);
        result->exclusive_ns = function_add(result->exclusive_ns, exclusive);
    }
    shadow->state = FUNCTION_FRAME_IGNORED;
    return elapsed;
} /* function_commit_shadow() */

/*-------------------------------------------------------------------------*/
static void
function_add_child (size_t index, uint64_t elapsed)
/* Add a completed child interval to its real parent frame. */
{
    if (index > 0 && function_shadow[index-1].state != FUNCTION_FRAME_UNUSED)
        function_shadow[index-1].child_ns = function_add(
            function_shadow[index-1].child_ns, elapsed);
} /* function_add_child() */

/*-------------------------------------------------------------------------*/
static void
function_finish_frame (struct control_stack *frame, program_t *prog,
                       uint64_t now)
/* Resolve and finish one actual or synthetic control-stack frame. */
{
    size_t index = function_shadow_index(frame);
    function_shadow_t *shadow = function_shadow + index;
    function_result_t *result;

    if (shadow->state == FUNCTION_FRAME_UNUSED
     || shadow->state == FUNCTION_FRAME_IGNORED)
        return;
    if (frame->catch_call || !frame->funstart
     || frame->funstart == EFUN_FUNSTART
     || frame->funstart == SIMUL_EFUN_FUNSTART
#ifdef USE_PYTHON
     || frame->funstart == PYTHON_EFUN_FUNSTART
#endif
       )
    {
        uint64_t children = shadow->child_ns;
        shadow->state = FUNCTION_FRAME_IGNORED;
        function_add_child(index, children);
        return;
    }
    function_resolve_shadow(index, prog, frame->funstart);
    result = shadow->result;
    function_add_child(index, function_commit_shadow(index, now));
    if (result && result->kind == PROFILER_LFUN)
        result->calls = function_add(result->calls, 1);
} /* function_finish_frame() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_push_frame (struct control_stack *frame, program_t *prog)
/* Synchronize the shadow stack after a control-stack push. */
{
    size_t index = function_shadow_index(frame);
    uint64_t now = function_now();
    if (index > 0)
    {
        function_resolve_shadow(index-1, prog, frame[-1].funstart);
    }
    function_shadow[index] = (function_shadow_t)
    {
        .enter_ns = now,
        .state = FUNCTION_FRAME_PENDING
    };
} /* lpc_profiler_push_frame() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_save_frame (struct control_stack *frame,
                         lpc_profiler_frame_state_t *state)
/* Save and temporarily remove the profiler state for <frame>. */
{
    size_t index = function_shadow_index(frame);

    *state = function_shadow[index];
    state->generation = function_generation;
    if (state->result)
    {
        function_result_t *result = state->result;

        if (result->active)
            result->active--;
    }
    memset(function_shadow + index, 0, sizeof(function_shadow[index]));
} /* lpc_profiler_save_frame() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_restore_frame (struct control_stack *frame,
                            lpc_profiler_frame_state_t *state)
/* Restore profiler state previously saved for <frame>. */
{
    function_shadow_t *shadow = function_shadow + function_shadow_index(frame);

    if (!lpc_profiler_functions_active
     || state->generation != function_generation)
    {
        memset(shadow, 0, sizeof(*shadow));
        return;
    }
    *shadow = *state;
    if (state->result)
    {
        function_result_t *result = state->result;

        result->active++;
    }
} /* lpc_profiler_restore_frame() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_pop_frame (struct control_stack *frame, program_t *prog)
/* Synchronize the shadow stack before a control-stack pop. */
{
    function_finish_frame(frame, prog, function_now());
} /* lpc_profiler_pop_frame() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_unwind_frames (struct control_stack *last,
                            struct control_stack *stop, program_t *prog)
/* Finish frames from <last> down to, but excluding, <stop>. */
{
    struct control_stack *frame;
    uint64_t now = function_now();

    for (frame = last; frame > stop; frame--)
    {
        function_finish_frame(frame, prog, now);
        if (frame > control_stack_start())
            prog = frame->prog;
    }
} /* lpc_profiler_unwind_frames() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_suspend_coroutine (coroutine_t *cr)
/* Save and pause the current coroutine profiler frame. */
{
    size_t index = function_shadow_index(csp);
    function_shadow_t *shadow = function_shadow + index;
    uint64_t now = function_now();

    if (shadow->state != FUNCTION_FRAME_PENDING
     && shadow->state != FUNCTION_FRAME_RUNNING)
        return;
    function_resolve_shadow(index, cr->prog, cr->funstart);
    if (shadow->result && cr->profiler_generation != function_generation)
    {
        function_result_t *result = shadow->result;

        cr->profiler_generation = function_generation;
        cr->profiler_result = result;
        result->calls = function_add(result->calls, 1);
    }
    function_add_child(index, function_commit_shadow(index, now));
} /* lpc_profiler_suspend_coroutine() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_resume_coroutine (coroutine_t *cr)
/* Restart a saved coroutine slice without counting another invocation. */
{
    size_t index = function_shadow_index(csp);
    function_result_t *result;

    if (cr->profiler_generation != function_generation)
    {
        function_shadow[index] = (function_shadow_t)
        {
            .enter_ns = function_now(),
            .state = FUNCTION_FRAME_RUNNING
        };
        cr->profiler_generation = 0;
        cr->profiler_result = NULL;
        return;
    }
    result = cr->profiler_result;
    function_shadow[index] = (function_shadow_t)
    {
        .enter_ns = function_now(),
        .result = result,
        .state = FUNCTION_FRAME_RUNNING,
        .recursive = result->active++ != 0
    };
} /* lpc_profiler_resume_coroutine() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_finish_coroutine (coroutine_t *cr)
/* Finish the current coroutine profiler slice. */
{
    size_t index = function_shadow_index(csp);
    function_shadow_t *shadow = function_shadow + index;

    if (shadow->state == FUNCTION_FRAME_PENDING
     || shadow->state == FUNCTION_FRAME_RUNNING)
        function_add_child(index,
                           function_commit_shadow(index, function_now()));
    cr->profiler_generation = 0;
    cr->profiler_result = NULL;
} /* lpc_profiler_finish_coroutine() */

/*-------------------------------------------------------------------------*/
static uint32_t
frame_hash (string_t *program, int32 program_id, string_t *function,
            unsigned char kind)
/* Hash a frame identity. */
{
    uint32_t hash = UINT32_C(2166136261);

    hash = mix_hash(hash, (uintptr_t)program);
    hash = mix_hash(hash, (uintptr_t)(uint32_t)program_id);
    hash = mix_hash(hash, (uintptr_t)function);
    return mix_hash(hash, (uintptr_t)kind);
} /* frame_hash() */

/*-------------------------------------------------------------------------*/
static profiler_frame_t *
intern_frame (string_t *program, int32 program_id, string_t *function,
              unsigned char kind, Bool create)
/* Find, and optionally create, one frame identity. */
{
    profiler_frame_t *frame;
    uint32_t hash = frame_hash(program, program_id, function, kind);
    size_t bucket;

    if (!prepare_tables())
        return NULL;
    bucket = hash & (frame_table_size - 1);
    for (frame = frame_table[bucket]; frame; frame = frame->hash_next)
        if (frame->hash == hash && frame->program_id == program_id
         && frame->kind == kind && frame->program == program
         && frame->function == function)
            return frame;
    if (!create)
        return NULL;
    frame = xalloc(sizeof(*frame));
    if (!frame)
        return NULL;
    *frame = (profiler_frame_t)
    {
        .hash_next = frame_table[bucket],
        .all_next = all_frames,
        .program = ref_mstring(program),
        .function = ref_mstring(function),
        .hash = hash,
        .program_id = program_id,
        .kind = kind
    };
    frame_table[bucket] = frame;
    all_frames = frame;
    return frame;
} /* intern_frame() */

/*-------------------------------------------------------------------------*/
static uint32_t
stack_hash (profiler_frame_t * const *frames, size_t depth)
/* Hash a stack of frame identities. */
{
    uint32_t hash = UINT32_C(2166136261);
    size_t i;

    for (i = 0; i < depth; i++)
        hash = mix_hash(hash, (uintptr_t)frames[i]);
    return mix_hash(hash, (uintptr_t)depth);
} /* stack_hash() */

/*-------------------------------------------------------------------------*/
static profiler_stack_t *
find_stack (profiler_frame_t * const *frames, size_t depth, uint32_t hash)
/* Find an existing stack. */
{
    profiler_stack_t *stack;
    size_t bucket = hash & (stack_table_size - 1);

    for (stack = stack_table[bucket]; stack; stack = stack->hash_next)
        if (stack->hash == hash && stack->depth == depth
         && !memcmp(stack->frames, frames, depth * sizeof(*frames)))
            return stack;
    return NULL;
} /* find_stack() */

/*-------------------------------------------------------------------------*/
static profiler_stack_t *
new_stack (profiler_frame_t * const *frames, size_t depth, uint32_t hash)
/* Create a new stack, subject to max_stacks. */
{
    profiler_stack_t *stack;
    size_t bucket;

    if (stack_count >= (size_t)profiler_max_stacks)
        return NULL;
    stack = xalloc(sizeof(*stack) + depth * sizeof(*frames));
    if (!stack)
        return NULL;
    bucket = hash & (stack_table_size - 1);
    stack->hash_next = stack_table[bucket];
    stack->all_next = all_stacks;
    stack->samples = 0;
    stack->hash = hash;
    stack->depth = (unsigned short)depth;
    memcpy(stack->frames, frames, depth * sizeof(*frames));
    stack_table[bucket] = stack;
    all_stacks = stack;
    stack_count++;
    return stack;
} /* new_stack() */

/*-------------------------------------------------------------------------*/
static Bool
catch_frame (struct control_stack *p, struct control_stack *base,
             bytecode_p *last_catch)
/* Return true for the catch pseudo-frame recognized by collect_trace(). */
{
    bytecode_p pc;

    if (p <= base || p->funstart != p[-1].funstart)
        return MY_FALSE;
    pc = p->pc;
    if (!pc)
        return MY_FALSE;
    if (GET_CODE(pc) == F_LBRANCH)
    {
        short offset;
        pc++;
        GET_SHORT(offset, pc);
        if (offset <= 0)
            return MY_FALSE;
        pc += offset;
    }
    if (pc - p->funstart < 1 || GET_CODE(pc-1) != F_END_CATCH
     || *last_catch == pc)
        return MY_FALSE;
    *last_catch = pc;
    return MY_TRUE;
} /* catch_frame() */

/*-------------------------------------------------------------------------*/
static profiler_identity_t *
append_identity (profiler_identity_t *identities, size_t *head, size_t *depth,
                 string_t *program, int32 program_id, string_t *function,
                 unsigned char kind)
/* Append one frame, retaining the frames nearest the leaf. */
{
    size_t index;

    if (*depth < (size_t)profiler_max_depth)
        index = (*head + (*depth)++) % (size_t)profiler_max_depth;
    else
    {
        index = *head;
        *head = (*head + 1) % (size_t)profiler_max_depth;
    }
    identities[index] = (profiler_identity_t)
    {
        .program = program,
        .function = function,
        .program_id = program_id,
        .kind = kind
    };
    return identities + index;
} /* append_identity() */

/*-------------------------------------------------------------------------*/
static void
append_efun (profiler_identity_t *identities, size_t *head, size_t *depth,
             const char *name, profiler_frame_t **cache)
/* Append one efun identity to a bounded snapshot. */
{
    profiler_identity_t *identity;

    identity = append_identity(identities, head, depth, STR_EMPTY, 0, NULL,
                               PROFILER_EFUN);
    identity->efun_name = name;
    identity->efun_cache = cache;
} /* append_efun() */

/*-------------------------------------------------------------------------*/
static profiler_frame_t *
intern_identity (profiler_identity_t *identity)
/* Intern one identity after stack truncation is complete. */
{
    profiler_frame_t *frame;
    Bool create = stack_count < (size_t)profiler_max_stacks;

    if (identity->kind != PROFILER_EFUN)
        return intern_frame(identity->program, identity->program_id,
                            identity->function, identity->kind, create);

    frame = *identity->efun_cache;
    if (!frame)
    {
        string_t *function;

        function = new_tabled(identity->efun_name, STRING_ASCII);
        if (!function)
            return NULL;
        frame = intern_frame(STR_EMPTY, 0, function, PROFILER_EFUN, create);
        free_mstring(function);
        if (!frame)
            return NULL;
        *identity->efun_cache = frame;
    }
    return frame;
} /* intern_identity() */

/*-------------------------------------------------------------------------*/
static void
append_coroutine (profiler_identity_t *identities, size_t *head,
                  size_t *depth, coroutine_t *cr)
/* Append an awaiting coroutine identity. */
{
    string_t *function;

    if (!cr || !cr->prog)
        return;
    if (cr->funstart < cr->prog->program
     || cr->funstart > PROGRAM_END(*cr->prog))
        function = STR_LPC_PROFILER_LAMBDA;
    else
        function = cr->prog->function_headers
                   [FUNCTION_HEADER_INDEX(cr->funstart)].name;
    append_identity(identities, head, depth, cr->prog->name,
                    cr->prog->id_number, function, PROFILER_COROUTINE);
} /* append_coroutine() */

/*-------------------------------------------------------------------------*/
static void
append_awaiters (profiler_identity_t *identities, size_t *head,
                 size_t *depth, coroutine_t *cr)
/* Append the outermost-to-innermost awaiter chain without looping. */
{
    coroutine_t *chain[MAX_TRACE];
    coroutine_t *scan;
    size_t count = 0;
    size_t i;

    for (scan = cr ? cr->awaiter : NULL;
         scan && count < MAX_TRACE;
         scan = scan->awaiter)
    {
        for (i = 0; i < count; i++)
            if (chain[i] == scan)
                return;
        chain[count++] = scan;
    }
    while (count)
        append_coroutine(identities, head, depth, chain[--count]);
} /* append_awaiters() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_record_sample (bytecode_p pc, int instruction,
                            int weight,
                            struct control_stack *base,
                            struct control_stack *top,
                            program_t *current_program,
                            coroutine_t *current_coroutine)
/* Snapshot and aggregate the current LPC call stack. */
{
    profiler_identity_t identities[MAX_TRACE];
    profiler_frame_t *frames[MAX_TRACE];
    size_t head = 0;
    size_t depth = 0;
    struct control_stack *p;
    bytecode_p last_catch = NULL;
    svalue_t ob = const0;
    profiler_stack_t *stack;
    uint32_t hash;
    p_uint sample_weight = weight > 0 ? (p_uint)weight : 1;
    size_t i, j;

    if (!lpc_profiler_sampling_active || !current_program || top < base)
        return;
    if (!prepare_tables())
        goto dropped;

    for (p = base; p <= top; p++)
    {
        bytecode_p dump_pc;
        program_t *prog;
        program_t *obprog = NULL;
        coroutine_t *cr;
        string_t *program;
        string_t *function;
        int32 program_id;
        unsigned char kind;

        if (p->extern_call)
        {
            struct control_stack *q = p;
            for (;;)
            {
                if (++q > top)
                {
                    ob = current_object;
                    break;
                }
                if (q->extern_call)
                {
                    ob = q->ob;
                    break;
                }
            }
            last_catch = NULL;
        }
        if (ob.type == T_OBJECT && ob.u.ob->prog)
            obprog = ob.u.ob->prog;
        else if (ob.type == T_LWOBJECT)
            obprog = ob.u.lwob->prog;

        if (p == top)
        {
            dump_pc = pc;
            prog = current_program;
            cr = current_coroutine;
        }
        else
        {
            dump_pc = p[1].pc;
            prog = p[1].prog;
            cr = p[1].coroutine;
        }
        if (catch_frame(p, base, &last_catch) || !prog || !dump_pc)
            continue;

        if (cr)
        {
            append_awaiters(identities, &head, &depth, cr);
            program = prog->name;
            program_id = prog->id_number;
            function = p->funstart < prog->program
                       || p->funstart > PROGRAM_END(*prog)
                       ? STR_LPC_PROFILER_LAMBDA
                       : prog->function_headers
                         [FUNCTION_HEADER_INDEX(p->funstart)].name;
            kind = PROFILER_COROUTINE;
        }
        else if (p->funstart == SIMUL_EFUN_FUNSTART)
        {
            program = obprog ? obprog->name : STR_EMPTY;
            program_id = obprog ? obprog->id_number : 0;
            function = STR_LPC_PROFILER_SEFUN;
            kind = PROFILER_SEFUN;
        }
        else if (p->funstart == EFUN_FUNSTART)
        {
            const char *name;

            if (p->instruction < 0
             || p->instruction > LAST_INSTRUCTION_CODE)
                continue;
            name = instrs[p->instruction].name;
            if (!name)
                continue;
            append_efun(identities, &head, &depth, name,
                        efun_frames + p->instruction);
            continue;
        }
#ifdef USE_PYTHON
        else if (p->funstart == PYTHON_EFUN_FUNSTART)
        {
            if (p->instruction < 0
             || p->instruction >= (int)PYTHON_EFUN_TABLE_SIZE)
                continue;
            append_efun(identities, &head, &depth,
                        closure_python_efun_to_string(
                            p->instruction + CLOSURE_PYTHON_EFUN),
                        python_efun_frames + p->instruction);
            continue;
        }
#endif
        else if (p->funstart < prog->program
              || p->funstart > PROGRAM_END(*prog))
        {
            program = obprog ? obprog->name : STR_EMPTY;
            program_id = obprog ? obprog->id_number : 0;
            function = STR_LPC_PROFILER_LAMBDA;
            kind = PROFILER_LAMBDA;
        }
        else
        {
            program = prog->name;
            program_id = prog->id_number;
            function = prog->function_headers
                       [FUNCTION_HEADER_INDEX(p->funstart)].name;
            kind = PROFILER_LFUN;
        }
        append_identity(identities, &head, &depth, program, program_id,
                        function, kind);
    }

    if (instruction >= EFUN_OFFSET && instruction <= LAST_INSTRUCTION_CODE
     && instrs[instruction].name && top->funstart != EFUN_FUNSTART
#ifdef USE_PYTHON
     && top->funstart != PYTHON_EFUN_FUNSTART
#endif
       )
    {
        append_efun(identities, &head, &depth, instrs[instruction].name,
                    efun_frames + instruction);
    }
    if (!depth)
        goto dropped;

    for (i = 0; i < depth; i++)
    {
        frames[i] = intern_identity(identities + head);
        if (!frames[i])
            goto dropped;
        if (++head == (size_t)profiler_max_depth)
            head = 0;
    }

    hash = stack_hash(frames, depth);
    stack = find_stack(frames, depth, hash);
    if (!stack)
        stack = new_stack(frames, depth, hash);
    if (!stack)
        goto dropped;

    stack->samples = profiler_add(stack->samples, sample_weight);
    profiler_samples = profiler_add(profiler_samples, sample_weight);
    frames[depth-1]->self_samples = profiler_add(
        frames[depth-1]->self_samples, sample_weight);
    for (i = 0; i < depth; i++)
    {
        for (j = 0; j < i; j++)
            if (frames[j] == frames[i])
                break;
        if (j == i)
            frames[i]->total_samples = profiler_add(
                frames[i]->total_samples, sample_weight);
    }
    return;

dropped:
    profiler_dropped_samples = profiler_add(profiler_dropped_samples,
                                             sample_weight);
} /* lpc_profiler_record_sample() */

/*-------------------------------------------------------------------------*/
mp_int
lpc_profiler_interval (void)
/* Return the configured sampling interval in microseconds. */
{
    return profiler_interval;
} /* lpc_profiler_interval() */

/*-------------------------------------------------------------------------*/
static svalue_t *
mapping_field (mapping_t *map, const char *name)
/* Locate a writable field in a rooted mapping. */
{
    svalue_t *value;

    push_c_string(inter_sp, name);
    value = get_map_lvalue(map, inter_sp);
    if (!value)
        outofmem(sizeof(*value), "LPC profiler report field");
    pop_stack();
    return value;
} /* mapping_field() */

/*-------------------------------------------------------------------------*/
static const char *
kind_name (unsigned char kind)
/* Return the LPC name for a profiler frame kind. */
{
    switch (kind)
    {
    case PROFILER_LFUN:      return "lfun";
    case PROFILER_COROUTINE: return "coroutine";
    case PROFILER_LAMBDA:    return "lambda";
    case PROFILER_EFUN:      return "efun";
    case PROFILER_SEFUN:     return "sefun";
    default:                 return "lfun";
    }
} /* kind_name() */

/*-------------------------------------------------------------------------*/
static mapping_t *
new_mapping (svalue_t *root, size_t size)
/* Allocate and immediately root a mapping. */
{
    mapping_t *map = allocate_mapping((mp_int)size, 1);

    if (!map)
        outofmem(size, "LPC profiler report");
    put_mapping(root, map);
    return map;
} /* new_mapping() */

/*-------------------------------------------------------------------------*/
static void
put_frame_fields (mapping_t *map, profiler_frame_t *frame, Bool samples)
/* Populate common report fields for one frame. */
{
    put_ref_string(mapping_field(map, "program"), frame->program);
    put_number(mapping_field(map, "program_id"), frame->program_id);
    put_ref_string(mapping_field(map, "function"), frame->function);
    put_c_string(mapping_field(map, "kind"), kind_name(frame->kind));
    if (samples)
    {
        put_number(mapping_field(map, "self_samples"),
                   profiler_number(frame->self_samples));
        put_number(mapping_field(map, "total_samples"),
                   profiler_number(frame->total_samples));
    }
} /* put_frame_fields() */

/*-------------------------------------------------------------------------*/
static int
compare_frame_identity (const profiler_frame_t *a, const profiler_frame_t *b)
/* Compare frame identities in report order. */
{
    int result = mstrcmp(a->program, b->program);

    if (result)
        return result;
    result = mstrcmp(a->function, b->function);
    if (result)
        return result;
    if (a->program_id != b->program_id)
        return a->program_id < b->program_id ? -1 : 1;
    return (int)a->kind - (int)b->kind;
} /* compare_frame_identity() */

/*-------------------------------------------------------------------------*/
static int
compare_frames (const void *left, const void *right)
/* Sort aggregate function rows as documented. */
{
    profiler_frame_t *a = *(profiler_frame_t * const *)left;
    profiler_frame_t *b = *(profiler_frame_t * const *)right;

    if (a->self_samples != b->self_samples)
        return a->self_samples < b->self_samples ? 1 : -1;
    if (a->total_samples != b->total_samples)
        return a->total_samples < b->total_samples ? 1 : -1;
    return compare_frame_identity(a, b);
} /* compare_frames() */

/*-------------------------------------------------------------------------*/
static int
compare_stacks (const void *left, const void *right)
/* Sort stacks by samples with a deterministic frame-identity tie break. */
{
    profiler_stack_t *a = *(profiler_stack_t * const *)left;
    profiler_stack_t *b = *(profiler_stack_t * const *)right;
    size_t common;
    int result;

    if (a->samples != b->samples)
        return a->samples < b->samples ? 1 : -1;
    common = a->depth < b->depth ? a->depth : b->depth;
    for (size_t i = 0; i < common; i++)
    {
        result = compare_frame_identity(a->frames[i], b->frames[i]);
        if (result)
            return result;
    }
    return (int)a->depth - (int)b->depth;
} /* compare_stacks() */

/*-------------------------------------------------------------------------*/
static void
put_common_status (mapping_t *map)
/* Populate fields common to status and report. */
{
    put_number(mapping_field(map, "active"),
               lpc_profiler_sampling_active || lpc_profiler_functions_active);
    put_c_string(mapping_field(map, "mode"),
                 !profiler_has_mode ? "none"
                 : profiler_function_mode ? "functions" : "sample");
    put_number(mapping_field(map, "elapsed_us"),
               profiler_number(current_elapsed()));
    put_number(mapping_field(map, "interval"),
               profiler_has_mode && !profiler_function_mode
               ? profiler_interval : 0);
    put_number(mapping_field(map, "max_depth"),
               profiler_has_mode && !profiler_function_mode
               ? profiler_max_depth : 0);
    put_number(mapping_field(map, "max_stacks"),
               profiler_has_mode && !profiler_function_mode
               ? profiler_max_stacks : 0);
    put_number(mapping_field(map, "samples"),
               profiler_function_mode ? 0
               : profiler_number(profiler_samples));
    put_number(mapping_field(map, "dropped_samples"),
               profiler_function_mode ? 0
               : profiler_number(profiler_dropped_samples));
    put_number(mapping_field(map, "targets"),
               profiler_function_mode ? (p_int)function_target_count : 0);
} /* put_common_status() */

/*-------------------------------------------------------------------------*/
static void
make_status (svalue_t *result)
/* Build the lightweight status mapping. */
{
    mapping_t *map = new_mapping(result, 9);
    put_common_status(map);
} /* make_status() */

/*-------------------------------------------------------------------------*/
static int
compare_function_results (const void *left, const void *right)
/* Sort exact function rows in documented order. */
{
    function_result_t *a = *(function_result_t * const *)left;
    function_result_t *b = *(function_result_t * const *)right;
    int result;

    if (a->inclusive_ns != b->inclusive_ns)
        return a->inclusive_ns < b->inclusive_ns ? 1 : -1;
    if (a->exclusive_ns != b->exclusive_ns)
        return a->exclusive_ns < b->exclusive_ns ? 1 : -1;
    if (a->calls != b->calls)
        return a->calls < b->calls ? 1 : -1;
    result = mstrcmp(function_targets[a->target].program,
                     function_targets[b->target].program);
    if (result)
        return result;
    result = mstrcmp(function_targets[a->target].function,
                     function_targets[b->target].function);
    if (result)
        return result;
    if (a->program_id != b->program_id)
        return a->program_id < b->program_id ? -1 : 1;
    return (int)a->kind - (int)b->kind;
} /* compare_function_results() */

/*-------------------------------------------------------------------------*/
static void
make_function_report (svalue_t *result)
/* Build a chosen-function report. */
{
    mapping_t *map = new_mapping(result, 4);
    vector_t *functions;
    function_result_t *row;
    function_result_t **sorted;
    size_t count = 0;
    size_t i;

    put_number(mapping_field(map, "active"), lpc_profiler_functions_active);
    put_c_string(mapping_field(map, "mode"), "functions");
    put_number(mapping_field(map, "elapsed_us"),
               profiler_number(current_elapsed()));
    for (row = function_results; row; row = row->next)
        if (row->calls)
            count++;
    functions = allocate_array_unlimited(count);
    put_array(mapping_field(map, "functions"), functions);
    if (!count)
        return;
    sorted = xalloc_with_error_handler(count * sizeof(*sorted));
    if (!sorted)
        outofmem(count, "LPC profiler function result sort");
    i = 0;
    for (row = function_results; row; row = row->next)
        if (row->calls)
            sorted[i++] = row;
    qsort(sorted, count, sizeof(*sorted), compare_function_results);
    for (i = 0; i < count; i++)
    {
        function_target_t *target;
        mapping_t *fields;

        row = sorted[i];
        target = function_targets + row->target;
        fields = new_mapping(functions->item + i, 7);
        put_ref_string(mapping_field(fields, "program"), target->program);
        put_number(mapping_field(fields, "program_id"), row->program_id);
        put_ref_string(mapping_field(fields, "function"), target->function);
        put_c_string(mapping_field(fields, "kind"), kind_name(row->kind));
        put_number(mapping_field(fields, "calls"),
                   function_number(row->calls));
        put_number(mapping_field(fields, "inclusive_us"),
                   function_number(row->inclusive_ns / 1000));
        put_number(mapping_field(fields, "exclusive_us"),
                   function_number(row->exclusive_ns / 1000));
    }
    pop_stack();
} /* make_function_report() */

/*-------------------------------------------------------------------------*/
static void
make_report (svalue_t *result)
/* Build a complete sampling report. */
{
    mapping_t *map;
    vector_t *functions;
    vector_t *stacks;
    profiler_frame_t **sorted_frames = NULL;
    profiler_stack_t **sorted_stacks = NULL;
    profiler_frame_t *frame;
    profiler_stack_t *stack;
    size_t function_count = 0;
    size_t i;

    if (profiler_function_mode)
    {
        make_function_report(result);
        return;
    }
    map = new_mapping(result, 11);
    put_common_status(map);
    for (frame = all_frames; frame; frame = frame->all_next)
        if (frame->self_samples || frame->total_samples)
            function_count++;

    functions = allocate_array_unlimited(function_count);
    put_array(mapping_field(map, "functions"), functions);
    if (function_count)
    {
        sorted_frames = xalloc_with_error_handler(
                            function_count * sizeof(*sorted_frames));
        if (!sorted_frames)
            outofmem(function_count, "LPC profiler function sort");
        i = 0;
        for (frame = all_frames; frame; frame = frame->all_next)
            if (frame->self_samples || frame->total_samples)
                sorted_frames[i++] = frame;
        qsort(sorted_frames, function_count, sizeof(*sorted_frames),
              compare_frames);
        for (i = 0; i < function_count; i++)
        {
            mapping_t *row = new_mapping(functions->item + i, 6);
            put_frame_fields(row, sorted_frames[i], MY_TRUE);
        }
        pop_stack(); /* Free the sorted frame array and its error handler. */
    }

    stacks = allocate_array_unlimited(stack_count);
    put_array(mapping_field(map, "stacks"), stacks);
    if (!stack_count)
        return;
    sorted_stacks = xalloc_with_error_handler(
                        stack_count * sizeof(*sorted_stacks));
    if (!sorted_stacks)
        outofmem(stack_count, "LPC profiler stack sort");
    i = 0;
    for (stack = all_stacks; stack; stack = stack->all_next)
        sorted_stacks[i++] = stack;
    qsort(sorted_stacks, stack_count, sizeof(*sorted_stacks), compare_stacks);
    for (i = 0; i < stack_count; i++)
    {
        mapping_t *row = new_mapping(stacks->item + i, 2);
        vector_t *frames;
        size_t j;

        stack = sorted_stacks[i];
        put_number(mapping_field(row, "samples"),
                   profiler_number(stack->samples));
        frames = allocate_array_unlimited(stack->depth);
        put_array(mapping_field(row, "frames"), frames);
        for (j = 0; j < stack->depth; j++)
        {
            mapping_t *frame_map = new_mapping(frames->item + j, 4);
            put_frame_fields(frame_map, stack->frames[j], MY_FALSE);
        }
    }
    pop_stack(); /* Free the sorted stack array and its error handler. */
} /* make_report() */

/*-------------------------------------------------------------------------*/
static svalue_t *
option_value (mapping_t *options, const char *name)
/* Return a mapping option, or &const0 when absent. */
{
    svalue_t *value;

    push_c_string(inter_sp, name);
    value = get_map_value(options, inter_sp);
    pop_stack();
    return value;
} /* option_value() */

/*-------------------------------------------------------------------------*/
static void
check_no_options (svalue_t *options)
/* Accept no option argument or an empty ordinary mapping. */
{
    if (options->type == T_NUMBER && !options->u.number)
        return;
    if (options->u.map->num_values != 1)
        errorf("lpc_profiler(): options mapping must have one value per key.\n");
    if (MAP_SIZE(options->u.map))
        errorf("lpc_profiler(): this action takes no options.\n");
} /* check_no_options() */

/*-------------------------------------------------------------------------*/
static void
resolve_target_function (program_t *prog, string_t **program,
                         string_t **function)
/* Resolve <function> in <prog> to the function's defining program and name. */
{
    const program_t *definition;
    function_t *header;
    int index;

    index = find_function(*function, prog);
    if (index < 0)
        return;
    header = get_function_header_extended(prog, index, &definition, NULL);
    if (*program != definition->name)
    {
        free_mstring(*program);
        *program = ref_mstring(definition->name);
    }
    if (*function != header->name)
    {
        free_mstring(*function);
        *function = ref_mstring(header->name);
    }
} /* resolve_target_function() */

/*-------------------------------------------------------------------------*/
static Bool
target_identity (svalue_t *descriptor, string_t **program,
                 string_t **function, Bool allocate)
/* Validate one target and optionally return counted, tabled names. */
{
    program_t *target_prog = NULL;
    string_t *program_name;
    string_t *function_name;

    if (descriptor->type == T_CLOSURE)
    {
        lfun_closure_t *closure;
        program_t *prog;
        Bool inherited;

        if (descriptor->x.closure_type != CLOSURE_LFUN)
            errorf("lpc_profiler(): target closure is not an lfun closure.\n");
        closure = descriptor->u.lfun_closure;
        if (closure->fun_ob.type == T_OBJECT
         && closure->fun_ob.u.ob->flags & O_DESTRUCTED)
            errorf("lpc_profiler(): target closure object is destructed.\n");
        closure_lookup_lfun_prog(closure, &prog, &function_name, &inherited);
        if (!prog || !function_name || function_name == STR_UNDEFINED)
            errorf("lpc_profiler(): target closure is no longer valid.\n");
        if (allocate)
        {
            *program = ref_mstring(prog->name);
            *function = ref_mstring(function_name);
        }
        return MY_TRUE;
    }
    if (descriptor->type == T_POINTER && VEC_SIZE(descriptor->u.vec) == 2)
    {
        svalue_t *first = descriptor->u.vec->item;
        svalue_t *second = first + 1;

        if (second->type != T_STRING || !mstrsize(second->u.str)
         || strlen(get_txt(second->u.str)) != mstrsize(second->u.str))
            errorf("lpc_profiler(): target function must be a non-empty "
                   "string without null bytes.\n");
        function_name = second->u.str;
        if (first->type == T_OBJECT)
        {
            object_t *ob = first->u.ob;

            if (ob->flags & O_DESTRUCTED)
                errorf("lpc_profiler(): target object is destructed.\n");
            if (O_PROG_SWAPPED(ob))
            {
                ob->time_of_ref = current_time;
                if (load_ob_from_swap(ob) < 0)
                    errorf("Out of memory\n");
            }
            program_name = ob->prog->name;
            target_prog = ob->prog;
            if (allocate)
                *program = ref_mstring(program_name);
        }
        else if (first->type == T_STRING)
        {
            const char *name;
            size_t length = mstrsize(first->u.str);

            if (!length || length > MAXPATHLEN - 2
             || strlen(get_txt(first->u.str)) != length)
                errorf("lpc_profiler(): invalid target program name.\n");
            name = make_name_sane(get_txt(first->u.str), false, true);
            if (!name)
                name = get_txt(first->u.str);
            if (!*name || !strcmp(name, ".c") || !legal_path(name))
                errorf("lpc_profiler(): invalid target program name.\n");
            if (allocate)
            {
                *program = new_tabled(name, first->u.str->info.unicode);
                if (!*program)
                    return MY_FALSE;
                {
                    object_t *ob = find_object(*program);

                    if (ob && !(ob->flags & O_DESTRUCTED))
                    {
                        if (O_PROG_SWAPPED(ob))
                        {
                            ob->time_of_ref = current_time;
                            if (load_ob_from_swap(ob) < 0)
                            {
                                free_mstring(*program);
                                *program = NULL;
                                errorf("Out of memory\n");
                            }
                        }
                        if (mstreq(ob->prog->name, *program))
                            target_prog = ob->prog;
                    }
                }
            }
        }
        else
            errorf("lpc_profiler(): target program must be a string or object.\n");
        if (allocate)
        {
            *function = new_n_unicode_tabled(get_txt(function_name),
                                              mstrsize(function_name));
            if (!*function)
            {
                free_mstring(*program);
                *program = NULL;
                return MY_FALSE;
            }
            if (target_prog)
                resolve_target_function(target_prog, program, function);
        }
        return MY_TRUE;
    }
    errorf("lpc_profiler(): target must be an lfun closure or a two-element array.\n");
    return MY_FALSE;
} /* target_identity() */

/*-------------------------------------------------------------------------*/
static function_target_t *
make_function_targets (svalue_t *value, size_t *result_count)
/* Validate, canonicalize, and deduplicate a target array. */
{
    function_target_t *targets;
    vector_t *descriptors;
    size_t count = 0;
    size_t i, j;
    p_int memory_before;

    if (value == &const0 || value->type != T_POINTER
     || !VEC_SIZE(value->u.vec))
        errorf("lpc_profiler(): targets must be a non-empty array.\n");
    descriptors = value->u.vec;
    for (i = 0; i < (size_t)VEC_SIZE(descriptors); i++)
        target_identity(descriptors->item + i, NULL, NULL, MY_FALSE);

    memory_before = xalloc_used();
    targets = xalloc((size_t)VEC_SIZE(descriptors) * sizeof(*targets));
    if (!targets)
        outofmem((size_t)VEC_SIZE(descriptors), "LPC profiler targets");
    for (i = 0; i < (size_t)VEC_SIZE(descriptors); i++)
    {
        string_t *program = NULL;
        string_t *function = NULL;

        if (!target_identity(descriptors->item + i, &program, &function,
                             MY_TRUE))
        {
            while (count)
            {
                free_mstring(targets[--count].program);
                free_mstring(targets[count].function);
            }
            xfree(targets);
            outofmem(sizeof(*targets), "LPC profiler target");
        }
        for (j = 0; j < count; j++)
            if (targets[j].program == program
             && targets[j].function == function)
                break;
        if (j < count)
        {
            free_mstring(program);
            free_mstring(function);
        }
        else
            targets[count++] = (function_target_t)
            {
                .program = program,
                .function = function
            };
    }
    used_memory_at_eval_start += xalloc_used() - memory_before;
    *result_count = count;
    return targets;
} /* make_function_targets() */

/*-------------------------------------------------------------------------*/
static Bool
same_function_targets (function_target_t *targets, size_t count)
/* Return true if <targets> describe the configured target set. */
{
    size_t i, j;

    if (count != function_target_count)
        return MY_FALSE;
    for (i = 0; i < count; i++)
    {
        for (j = 0; j < function_target_count; j++)
            if (targets[i].program == function_targets[j].program
             && targets[i].function == function_targets[j].function)
                break;
        if (j == function_target_count)
            return MY_FALSE;
    }
    return MY_TRUE;
} /* same_function_targets() */

/*-------------------------------------------------------------------------*/
static void
free_target_array (function_target_t *targets, size_t count)
/* Release an uninstalled target array. */
{
    size_t i;
    p_int memory_before = xalloc_used();

    for (i = 0; i < count; i++)
    {
        free_mstring(targets[i].program);
        free_mstring(targets[i].function);
    }
    xfree(targets);
    used_memory_at_eval_start += xalloc_used() - memory_before;
} /* free_target_array() */

/*-------------------------------------------------------------------------*/
static void
start_profiler (svalue_t *options)
/* Validate options and start the requested profiler mode. */
{
    mp_int interval = 10000;
    mp_int max_depth = DEFAULT_MAX_DEPTH;
    mp_int max_stacks = 4096;
    Bool reset = MY_TRUE;
    Bool functions = MY_FALSE;
    Bool have_interval = MY_FALSE;
    Bool have_max_depth = MY_FALSE;
    Bool have_max_stacks = MY_FALSE;
    Bool have_targets = MY_FALSE;
    size_t known = 0;
    size_t target_count = 0;
    mapping_t *map = NULL;
    svalue_t *value;
    svalue_t *target_value = &const0;
    function_target_t *targets = NULL;

    if (lpc_profiler_sampling_active || lpc_profiler_functions_active)
        errorf("lpc_profiler(): profiler is already active.\n");
    if (options->type == T_MAPPING)
    {
        map = options->u.map;
        if (map->num_values != 1)
            errorf("lpc_profiler(): options mapping must have one value per key.\n");

        value = option_value(map, "mode");
        if (value != &const0)
        {
            known++;
            if (value->type != T_STRING)
                errorf("lpc_profiler(): mode must be a string.\n");
            if (mstreq(value->u.str, STR_FUNCTIONS))
                functions = MY_TRUE;
            else if (!mstreq(value->u.str, STR_LPC_PROFILER_SAMPLE))
                errorf("lpc_profiler(): unknown mode '%s'.\n",
                       get_txt(value->u.str));
        }
        value = option_value(map, "reset");
        if (value != &const0)
        {
            known++;
            if (value->type != T_NUMBER)
                errorf("lpc_profiler(): reset must be an integer.\n");
            reset = value->u.number != 0;
        }
        value = option_value(map, "interval");
        if (value != &const0)
        {
            known++;
            have_interval = MY_TRUE;
            if (value->type != T_NUMBER || value->u.number < 100
             || value->u.number > 10000000)
                errorf("lpc_profiler(): interval must be between 100 and 10000000.\n");
            interval = value->u.number;
        }
        value = option_value(map, "max_depth");
        if (value != &const0)
        {
            known++;
            have_max_depth = MY_TRUE;
            if (value->type != T_NUMBER || value->u.number < 1
             || value->u.number > MAX_TRACE)
                errorf("lpc_profiler(): max_depth must be between 1 and %d.\n",
                       MAX_TRACE);
            max_depth = value->u.number;
        }
        value = option_value(map, "max_stacks");
        if (value != &const0)
        {
            known++;
            have_max_stacks = MY_TRUE;
            if (value->type != T_NUMBER || value->u.number < 1
             || value->u.number > 65536)
                errorf("lpc_profiler(): max_stacks must be between 1 and 65536.\n");
            max_stacks = value->u.number;
        }
        value = option_value(map, "targets");
        if (value != &const0)
        {
            known++;
            have_targets = MY_TRUE;
            target_value = value;
        }
        if ((size_t)MAP_SIZE(map) != known)
            errorf("lpc_profiler(): unknown option.\n");
    }

    if (functions)
    {
        if (have_interval || have_max_depth || have_max_stacks)
            errorf("lpc_profiler(): sampling options are invalid in functions mode.\n");
        if (!have_targets)
            errorf("lpc_profiler(): targets must be specified in functions mode.\n");
        targets = make_function_targets(target_value, &target_count);
    }
    else
    {
        if (have_targets)
            errorf("lpc_profiler(): targets are invalid in sample mode.\n");
        if (!lpc_profiler_signal_available)
            errorf("lpc_profiler(): SIGPROF is not available.\n");
    }
    if (!reset && profiler_has_mode
     && profiler_function_mode != functions)
    {
        if (targets)
            free_target_array(targets, target_count);
        errorf("lpc_profiler(): reset must be nonzero when changing mode.\n");
    }
    if (functions && !reset && profiler_has_mode
     && !same_function_targets(targets, target_count))
    {
        free_target_array(targets, target_count);
        errorf("lpc_profiler(): reset must be nonzero when changing targets.\n");
    }

    if (reset)
    {
        free_data();
        free_function_results();
        free_function_targets();
        profiler_samples = profiler_dropped_samples = 0;
        profiler_elapsed_ns = 0;
        profiler_started_ns = 0;
    }
    if (functions)
    {
        if (reset || !profiler_has_mode)
        {
            function_targets = targets;
            function_target_count = target_count;
            targets = NULL;
        }
        else
            free_target_array(targets, target_count);
    }
    else
    {
        profiler_interval = interval;
        profiler_max_depth = max_depth;
        profiler_max_stacks = max_stacks;
    }
    profiler_function_mode = functions;
    profiler_has_mode = MY_TRUE;
    start_clock();
    if (functions)
        lpc_profiler_functions_active = MY_TRUE;
    else
    {
        lpc_profiler_sampling_active = MY_TRUE;
        update_profiling_timer();
    }
} /* start_profiler() */

/*-------------------------------------------------------------------------*/
svalue_t *
v_lpc_profiler (svalue_t *sp, int num_arg)
/* EFUN lpc_profiler(). */
{
    svalue_t *arg = sp - num_arg + 1;
    svalue_t *options = num_arg >= 2 ? &arg[1] : &const0;
    enum { RESULT_STATUS, RESULT_REPORT } result;

    if (is_current_object_destructed())
        errorf("lpc_profiler(): current object is destructed.\n");
    if (!privilege_violation2(STR_LPC_PROFILER, arg, options, sp))
        errorf("lpc_profiler(): privilege denied.\n");

    if (mstreq(arg->u.str, STR_LPC_PROFILER_START))
    {
        start_profiler(options);
        result = RESULT_STATUS;
    }
    else if (mstreq(arg->u.str, STR_LPC_PROFILER_STOP))
    {
        check_no_options(options);
        if (lpc_profiler_functions_active)
        {
            if (csp >= control_stack_start())
                lpc_profiler_unwind_frames(csp, control_stack_start()-1,
                                           current_prog);
            stop_clock();
            lpc_profiler_functions_active = MY_FALSE;
            invalidate_function_generation();
        }
        else if (lpc_profiler_sampling_active)
        {
            stop_clock();
            lpc_profiler_sampling_active = MY_FALSE;
            update_profiling_timer();
        }
        result = RESULT_REPORT;
    }
    else if (mstreq(arg->u.str, STR_LPC_PROFILER_REPORT))
    {
        check_no_options(options);
        result = RESULT_REPORT;
    }
    else if (mstreq(arg->u.str, STR_LPC_PROFILER_RESET))
    {
        check_no_options(options);
        reset_data();
        result = RESULT_STATUS;
    }
    else if (mstreq(arg->u.str, STR_LPC_PROFILER_STATUS))
    {
        check_no_options(options);
        result = RESULT_STATUS;
    }
    else
        errorf("lpc_profiler(): unknown action '%s'.\n", get_txt(arg->u.str));

    sp = pop_n_elems(num_arg, sp);
    sp++;
    put_number(sp, 0);
    inter_sp = sp;
    if (result == RESULT_REPORT)
        make_report(sp);
    else
        make_status(sp);
    return sp;
} /* v_lpc_profiler() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_cleanup (void)
/* Stop the timer and release all profiler storage at shutdown. */
{
    if (lpc_profiler_sampling_active)
    {
        lpc_profiler_sampling_active = MY_FALSE;
        update_profiling_timer();
    }
    lpc_profiler_functions_active = MY_FALSE;
    free_data();
    free_function_results();
    free_function_targets();
    profiler_has_mode = MY_FALSE;
    profiler_function_mode = MY_FALSE;
    profiler_samples = profiler_dropped_samples = 0;
    profiler_elapsed_ns = profiler_started_ns = 0;
} /* lpc_profiler_cleanup() */

#ifdef GC_SUPPORT
/*-------------------------------------------------------------------------*/
void
lpc_profiler_clear_refs (void)
/* Clear GC references owned by profiler storage. */
{
    profiler_frame_t *frame;
    profiler_stack_t *stack;
    function_result_t *result;
    size_t i;

    if (frame_table)
        clear_memory_reference(frame_table);
    if (stack_table)
        clear_memory_reference(stack_table);
    for (frame = all_frames; frame; frame = frame->all_next)
    {
        clear_memory_reference(frame);
        clear_string_ref(frame->program);
        clear_string_ref(frame->function);
    }
    for (stack = all_stacks; stack; stack = stack->all_next)
        clear_memory_reference(stack);
    if (function_targets)
        clear_memory_reference(function_targets);
    for (i = 0; i < function_target_count; i++)
    {
        clear_string_ref(function_targets[i].program);
        clear_string_ref(function_targets[i].function);
    }
    for (result = function_results; result; result = result->next)
        clear_memory_reference(result);
} /* lpc_profiler_clear_refs() */

/*-------------------------------------------------------------------------*/
void
lpc_profiler_count_refs (void)
/* Reconstruct GC references owned by profiler storage. */
{
    profiler_frame_t *frame;
    profiler_stack_t *stack;
    function_result_t *result;
    size_t i;

    if (frame_table)
        note_malloced_block_ref(frame_table);
    if (stack_table)
        note_malloced_block_ref(stack_table);
    for (frame = all_frames; frame; frame = frame->all_next)
    {
        note_malloced_block_ref(frame);
        count_ref_from_string(frame->program);
        count_ref_from_string(frame->function);
    }
    for (stack = all_stacks; stack; stack = stack->all_next)
        note_malloced_block_ref(stack);
    if (function_targets)
        note_malloced_block_ref(function_targets);
    for (i = 0; i < function_target_count; i++)
    {
        count_ref_from_string(function_targets[i].program);
        count_ref_from_string(function_targets[i].function);
    }
    for (result = function_results; result; result = result->next)
        note_malloced_block_ref(result);
} /* lpc_profiler_count_refs() */
#else
void lpc_profiler_clear_refs (void) { NOOP; }
void lpc_profiler_count_refs (void) { NOOP; }
#endif /* GC_SUPPORT */

/***************************************************************************/
