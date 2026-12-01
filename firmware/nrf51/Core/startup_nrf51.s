/* STM32 无关：nRF51822 启动文件（Cortex-M0） */
  .syntax unified
  .cpu cortex-m0
  .thumb

  .section .isr_vector,"a",%progbits
  .type g_pfnVectors, %object
g_pfnVectors:
  .word _estack
  .word Reset_Handler
  .word Default_Handler          /* NMI */
  .word Default_Handler          /* HardFault */
  .rept 32
  .word Default_Handler          /* IRQ0..IRQ31 */
  .endr
  .size g_pfnVectors, .-g_pfnVectors

  .text
  .thumb_func
  .weak Reset_Handler
  .type Reset_Handler, %function
Reset_Handler:
  /* 拷 .data */
  ldr r0, =_sdata
  ldr r1, =_edata
  ldr r2, =_sidata
1:
  cmp r0, r1
  bhs 2f
  ldr r3, [r2]
  str r3, [r0]
  adds r0, #4
  adds r2, #4
  b 1b
2:
  /* 清 .bss */
  ldr r0, =_sbss
  ldr r1, =_ebss
  movs r3, #0
3:
  cmp r0, r1
  bhs 4f
  str r3, [r0]
  adds r0, #4
  b 3b
4:
  bl main
5:
  b 5b
  .size Reset_Handler, .-Reset_Handler

  .thumb_func
  .weak Default_Handler
  .type Default_Handler, %function
Default_Handler:
  b Default_Handler
  .size Default_Handler, .-Default_Handler
