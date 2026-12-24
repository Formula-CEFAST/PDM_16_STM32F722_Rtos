    .syntax unified
    .thumb

    .section .isr_vector,"a",%progbits
    .global g_bootVectors
    .balign 512
g_bootVectors:
    .word _estack
    .word Reset_Handler
    .word NMI_Handler
    .rept 4
    .word Default_Handler
    .endr
    .rept 4
    .word 0
    .endr
    .word Default_Handler  /* SVCall */
    .word Default_Handler  /* Debug monitor */
    .word 0
    .word Default_Handler  /* PendSV */
    .word Default_Handler  /* SysTick */
    .rept 104             /* Vetores externos do STM32F722, nenhum habilitado. */
    .word Default_Handler
    .endr

    .section .text.Reset_Handler,"ax",%progbits
    .global Reset_Handler
    .thumb_func
Reset_Handler:
    cpsid i
    ldr r0, =0xE000ED08  /* SCB->VTOR */
    ldr r1, =g_bootVectors
    str r1, [r0]
    dsb
    isb

    ldr r0, =_sidata
    ldr r1, =_sdata
    ldr r2, =_edata
1:  cmp r1, r2
    bhs 2f
    ldr r3, [r0], #4
    str r3, [r1], #4
    b 1b

2:  ldr r1, =_sbss
    ldr r2, =_ebss
    movs r3, #0
3:  cmp r1, r2
    bhs 4f
    str r3, [r1], #4
    b 3b

4:  bl main
    b Default_Handler

    .section .text.Default_Handler,"ax",%progbits
    .thumb_func
Default_Handler:
    b Default_Handler

    .weak NMI_Handler
    .thumb_set NMI_Handler, Default_Handler


    .section .text.Boot_StartApplication,"ax",%progbits
    .global Boot_StartApplication
    .thumb_func
Boot_StartApplication:
    movs r2, #0
    msr control, r2
    msr basepri, r2
    msr faultmask, r2
    msr msp, r0
    dsb
    isb
    cpsie i
    bx r1

    .section .note.GNU-stack,"",%progbits
