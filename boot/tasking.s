# tasking.s - low-level process context switching.
#
# Kernel policy is deliberately non-preemptible: the timer may switch only
# when its interrupt frame came from ring 3. Ring-0 ticks request a reschedule;
# the task switches later on user return or an explicit blocking/yield path.
# This keeps the single-CPU kernel heap, filesystem buffers, and VGA state
# from being concurrently modified by two kernel call paths.

    .section .text

# task_context_switch(out_esp_ptr, in_esp, in_cr3)
# The saved context is a cdecl call frame followed by its return address.
# When a process is selected again, this routine returns into its old caller,
# which then unwinds its own syscall or interrupt frame.
.globl task_context_switch
task_context_switch:
    pushfl
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi

    # Five saved dwords move the arguments from offsets 4/8/12 to 24/28/32.
    movl  24(%esp), %eax
    movl  %esp, (%eax)
    movl  28(%esp), %edx
    movl  32(%esp), %ecx
    movl  %ecx, %cr3
    movl  %edx, %esp

    popl  %edi
    popl  %esi
    popl  %ebx
    popl  %ebp
    popfl
    ret

# Returns the kernel trampoline address used as the first task's return target.
.globl task_first_entry_address
task_first_entry_address:
    movl  $task_first_trampoline, %eax
    ret

.globl task_first_trampoline
task_first_trampoline:
    call  task_first_entry
.Ltask_dead:
    cli
    hlt
    jmp   .Ltask_dead

# Idle uses the architectural STI;HLT pair to avoid losing a wakeup between
# checking the run queue and sleeping. Return with interrupts disabled.
.globl task_idle_halt
task_idle_halt:
    sti
    hlt
    cli
    ret
