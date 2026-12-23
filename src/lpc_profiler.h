#ifndef LPC_PROFILER_H__
#define LPC_PROFILER_H__ 1

#include "driver.h"
#include "typedefs.h"
#include "bytecode.h"

struct control_stack;

typedef struct lpc_profiler_frame_state_s
{
    uint64_t enter_ns;
    uint64_t child_ns;
    void *result;
    unsigned int generation;
    unsigned char state;
    Bool recursive;
} lpc_profiler_frame_state_t;

extern Bool lpc_profiler_sampling_active;
extern Bool lpc_profiler_functions_active;
extern Bool lpc_profiler_signal_available;

extern mp_int lpc_profiler_interval(void);
extern void lpc_profiler_record_sample(bytecode_p pc, int instruction,
                                      int weight,
                                      struct control_stack *base,
                                      struct control_stack *top,
                                      program_t *prog, coroutine_t *coroutine);
extern void lpc_profiler_push_frame(struct control_stack *frame,
                                    program_t *prog);
extern void lpc_profiler_pop_frame(struct control_stack *frame,
                                   program_t *prog);
extern void lpc_profiler_unwind_frames(struct control_stack *last,
                                       struct control_stack *stop,
                                       program_t *prog);
extern void lpc_profiler_save_frame(struct control_stack *frame,
                                    lpc_profiler_frame_state_t *state);
extern void lpc_profiler_restore_frame(struct control_stack *frame,
                                       lpc_profiler_frame_state_t *state);
extern void lpc_profiler_suspend_coroutine(coroutine_t *coroutine);
extern void lpc_profiler_resume_coroutine(coroutine_t *coroutine);
extern void lpc_profiler_finish_coroutine(coroutine_t *coroutine);
extern void lpc_profiler_clear_refs(void);
extern void lpc_profiler_count_refs(void);
extern void lpc_profiler_cleanup(void);

extern svalue_t *v_lpc_profiler(svalue_t *sp, int num_arg);

#endif /* LPC_PROFILER_H__ */
