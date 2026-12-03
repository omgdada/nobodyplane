# FreeRTOS V10.3.1 — handset copy

- **Kernel** (`tasks.c`, `queue.c`, `list.c`, `include/`, `heap_4.c`):
  copied from `firmware/drone/vendor/freertos` so both boards use the
  exact same V10.3.1 kernel.
- **Cortex-M3 port** (`portable/GCC/ARM_CM3/port.c`, `portmacro.h`):
  from the local STM32CubeF1 package
  `STM32Cube_FW_F1_V1.8.6/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM3`.
- **License**: see `LICENSE` (MIT).

Configuration is in `Core/FreeRTOSConfig.h` (72 MHz, 1 kHz tick, 8 KB heap).
Task layout is documented in `docs/software/freertos.md` §10.
