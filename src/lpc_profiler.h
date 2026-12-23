#ifndef LPC_PROFILER_H__
#define LPC_PROFILER_H__ 1

#include "driver.h"
#include "typedefs.h"
#include "bytecode.h"

struct control_stack;

extern Bool lpc_profiler_sampling_active;
extern Bool lpc_profiler_signal_available;

extern mp_int lpc_profiler_interval(void);
extern void lpc_profiler_record_sample(bytecode_p pc, int instruction,
                                      int weight,
                                      struct control_stack *base,
                                      struct control_stack *top,
                                      program_t *prog, coroutine_t *coroutine);
extern void lpc_profiler_clear_refs(void);
extern void lpc_profiler_count_refs(void);
extern void lpc_profiler_cleanup(void);

extern svalue_t *v_lpc_profiler(svalue_t *sp, int num_arg);

#endif /* LPC_PROFILER_H__ */
