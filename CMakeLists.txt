cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME STM32F429)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# =============================================================================
#  【用户区 1】你自己写的源文件
# =============================================================================
#
#  ★ 规则：这里每加一个 .c，就必须真实存在。写错路径 → 配置阶段立刻报错。
#    新增 .c 后必须重跑 `cmake --preset Debug`，不能只 --build。
#
#  ★ 为什么不写 file(GLOB ...)：
#    GLOB 在新增文件后不会自动感知。忘了重配置就会悄悄少编译一个文件，
#    然后链接时报一堆 undefined reference，排查很费时间。
#    一个个列出来虽然啰嗦，但漏了会立刻报错，反而安全。
#
#  ★ 路径说明：BSP 与本文件同级，所以是 ${CMAKE_CURRENT_SOURCE_DIR}/BSP/...
#    如果哪天把工程挪进 projects/ 子目录，这里要改成 ../../BSP/...
#
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # ---- App：应用层 ----
    # app_main.c        初始化编排 + 启动前自检 + 故障停机灯效
    # app_tasks.c       RTOS 任务划分、任务体、按键动作
    # app_touch_cal.c   触摸屏四点交互校准（按 B1 上电进入）
    # app_retarget.c    printf → VCP 重定向
    # app_lvgl.c        LVGL 初始化 + flush_cb + indev read_cb（B0.7）
    # app_ui.c          陀螺仪界面：三轴数值条 + 三轴曲线（B0.7d）
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_tasks.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_touch_cal.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_retarget.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_lvgl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_ui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_lcd_img.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_lcd_anim.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/lcd_img_moon.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/font_kai16.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/font_kai28.c
    # ---- 自检模块：统一 app_test_* 前缀，入口只有 app_test.h 一个 ----
    # app_test_runner.c     函数表 + 调度任务 + 汇总
    # app_test_sd.c         SD 卡（挂载/列目录/读写校验）
    # app_test_max30100.c   心率血氧（采 8 秒）
    # app_test_sensor.c     编码器 / AHT20 / BMP280
    # app_test_eeprom.c     AT24C64 跨页读写校验
    # app_test_jy901s.c     JY901S 串口姿态（收 2 秒帧）
    # app_test_flash.c      W25Q64 擦写校验（最后一个扇区）
    # app_freertos_hooks.c  FreeRTOS 故障钩子（栈溢出 / 堆耗尽），强符号覆盖 freertos.c 的 weak
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_freertos_hooks.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_runner.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_sd.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_max30100.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_sensor.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_eeprom.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_flash.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_test_jy901s.c

    # ---- BSP 板级：绑本板引脚的部分 ----
    # bsp_common.c     错误码字符串化 + 空转延时（无引脚依赖）
    # bsp_uart.c       UART1（VCP）：printf 重定向的落点
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_common.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_uart.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_led.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_key.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_sdram.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_lcd.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_touch.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_gyro.c
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_fault.c
    # bsp_sd.c         TF 卡板级适配（SPI4 + PE4），实现 sd_spi 要的 4 个 IO 回调
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_sd.c
    # bsp_max30100.c   心率血氧 MAX30100（I2C3）+ 心率血氧算法
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_max30100.c
    # bsp_encoder.c    旋转编码器（TIM2 硬件编码器模式）
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_encoder.c
    # bsp_aht20.c      温湿度 AHT20（I2C3）
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_aht20.c
    # bsp_bmp280.c     气压温度 BMP280（I2C3）+ 手册补偿算法
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_bmp280.c
    # bsp_at24c64.c    EEPROM AT24C64（I2C3 / 0x50），写操作按 32B 页拆分
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_at24c64.c
    # bsp_jy901s.c     JY901S 姿态模块（UART5），占全局 UART RX 回调
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_jy901s.c
    # bsp_w25q64.c     SPI NOR Flash（与 TF 卡共用 SPI4，片选 PE3）
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Src/bsp_w25q64.c

    # ---- BSP 芯片级：与引脚无关的器件驱动 ----
    # ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/l3gd20/src/l3gd20.c
    # ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/ili9341/src/ili9341.c
    # sd_spi.c   SPI 模式 SD/TF 卡协议层（ST 官方，只依赖 4 个 IO 回调）
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/sd_spi/src/sd_spi.c

    # ---- BSP 工具层 ----
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Framework/Src/fps_probe.c
)

# ★ 这里**不要**再列 FatFs 的源文件（ff.c / diskio.c / ff_gen_drv.c /
#   user_diskio.c / fatfs.c）。CubeMX 已经在 cmake/stm32cubemx/CMakeLists.txt
#   里建了 FatFs 的 OBJECT 库并挂进 MX_LINK_LIBS，重复列会导致符号重定义。
#   （2026-11-06 踩过一次：ff.c 被编译两遍，链接时才炸。）
#
# ★ 也不要加 option/ccsbcs.c。它开头有 #if !_TBLDEF || !_USE_LFN 的 #error，
#   而本工程 _USE_LFN = 0（只用 8.3 短名），不需要码表转换，加进去直接编译失败。
#   将来若要支持中文长文件名，得在 ffconf.h 改 _USE_LFN=1 + _CODE_PAGE=936，
#   并按 CubeMX 的做法引入 cc936.c。

# =============================================================================
#  【用户区 2】头文件搜索路径
# =============================================================================
#
#  ★ 只写目录，不写文件。目录不存在时 CMake 不报错，但 #include 会失败。
#  ★ 顺序不影响功能，但建议按"就近原则"排：先自己的，再共享的。
#
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # ---- App ----
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Inc

    # ---- BSP：注意 Components 下是 Inc 还是 inc，大小写必须准 ----
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/u429_disco_01/Inc
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/l3gd20/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/ili9341/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/sd_spi/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Framework/Inc

    # ---- FatFs ----
    ${CMAKE_CURRENT_SOURCE_DIR}/Middlewares/Third_Party/FatFs/src
    ${CMAKE_CURRENT_SOURCE_DIR}/FATFS/App
    ${CMAKE_CURRENT_SOURCE_DIR}/FATFS/Target
)

# =============================================================================
#  【用户区 2.5】LVGL v8.3（仓库级中间件，不归 CubeMX 管）
# =============================================================================
#
#  ★ 为什么不把 192 个 .c 逐个列出来：
#    上面【用户区 1】说的"不用 GLOB"是针对**自己的代码**——漏编译会报
#    undefined reference，逐个列能立刻发现。但 LVGL 是第三方库，
#    文件清单由上游决定，手抄 192 行既无意义又必然抄错。
#    这里用 GLOB_RECURSE，代价是**升级 LVGL 版本后必须重跑
#    `cmake --preset Debug`**，否则新增文件不会进构建。
#
#  ★ 为什么建独立 target 而不是塞进 target_sources(主程序)：
#    ① 只有它能加 LV_CONF_INCLUDE_SIMPLE 这个宏（主程序加了会影响 App/BSP
#       里任何 include "lv_conf.h" 的地方，语义变模糊）；
#    ② LVGL 需要 -Wno-... 屏蔽一堆第三方警告，不能污染自己的代码。
#
set(LVGL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/Middlewares/Third_Party/LVGL/lvgl)

file(GLOB_RECURSE LVGL_SRC CONFIGURE_DEPENDS
    ${LVGL_DIR}/src/*.c
)

add_library(lvgl STATIC ${LVGL_SRC})

target_include_directories(lvgl PUBLIC
    ${LVGL_DIR}                 # 让上层写 #include "lvgl/lvgl.h"
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Inc    # lv_conf.h 在这，配合 LV_CONF_INCLUDE_SIMPLE
    # lv_conf.h 里 LV_TICK_CUSTOM_INCLUDE 指向 lv_freertos_tick.h，它在这
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Framework/Inc
)

# ★ 两个宏缺一不可：
#   LV_CONF_INCLUDE_SIMPLE —— 告诉 LVGL "配置就在 include 路径里找 lv_conf.h"，
#                             不走默认的 ../../lv_conf.h 相对路径。
#   LV_LVGL_H_INCLUDE_SIMPLE — 同理，让 lvgl/src/lvgl.h 用 "lvgl.h" 而非相对路径。
target_compile_definitions(lvgl PUBLIC
    LV_CONF_INCLUDE_SIMPLE
    LV_LVGL_H_INCLUDE_SIMPLE
)

# ★ 继承 stm32cubemx 的 include 路径与宏（STM32F429xx / USE_HAL_DRIVER）。
#   没有它，lv_gpu_stm32_dma2d.c 里 #include LV_GPU_DMA2D_CMSIS_INCLUDE
#   展开成 "stm32f4xx.h" 会找不到文件。
target_link_libraries(lvgl PUBLIC stm32cubemx)

# ★ LVGL 是第三方代码，警告不归我们管。只关掉"会淹没有用信息"的那几个，
#   不整体 -w（整体关闭会连真正的隐患一起藏起来）。
#
#   -Wno-unused-function：v8.3.11 的 lv_gpu_stm32_dma2d.c 里有 3 个函数
#     （_lv_draw_stm32_dma2d_copy_buffer / lv_gpu_stm32_dma2d_wait_cb /
#       lv_draw_stm32_dma2d_img）在当前配置下不可达，是上游遗留。
#     它们是 static，不参与链接，纯属噪音。
target_compile_options(lvgl PRIVATE
    -Wno-unused-parameter
    -Wno-unused-variable
    -Wno-unused-function
    -Wno-missing-field-initializers
    -Wno-sign-compare
)

# =============================================================================
#  【用户区 3】编译宏
# =============================================================================
#
#  ★ 这里的宏对所有源文件生效。CubeMX 自己的 MX_Defines_Syms 在
#    cmake/stm32cubemx/CMakeLists.txt 里，不要动那个文件。
#
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # ---- 应用标识 ----
    APP_NAME="STM32F429-B0"

    # ---- BSP 日志开关：调试打开，发布关掉 ----
    # BSP_LOG_ENABLE=0

    # ---- 芯片型号，供 BSP 内部做条件编译 ----
    BSP_BOARD_MB1075_C01
)


# =============================================================================
#  【用户区 4】链接选项
# =============================================================================
#
#  ★ 下面这行开启 printf 的浮点格式化（%f / %e / %g）。
#
#  【为什么需要显式开】
#    cmake/gcc-arm-none-eabi.cmake 里链接了 --specs=nano.specs，
#    也就是用 newlib-nano —— ARM 为嵌入式裁剪的 C 库。为了省 flash，
#    它把 printf 的浮点格式化**整个删掉了**，%f 会输出空字符串。
#    （在 STM32CubeIDE 里对应 Project Properties → MCU Settings →
#      "Use float with printf from newlib-nano" 这个勾；换到 CMake
#      工具链后没有这个界面了，只能手动加参数。）
#
#  【两个开关缺一不可】
#    -u _printf_float  链接器强制拉入浮点版 printf。
#                      不加 → %f 永远是空的。
#    链接 m            浮点版 printf 内部要调 libm 的 __ieee754_* 系列。
#                      不加 → 链接报 undefined reference to __ieee754_dtoa_r
#
#  【代价】
#    FLASH +7~10 KB（当前 63.6KB → 约 71~74KB，占 2MB 的 3.5%，可忽略）
#    RAM   +约 200 B（浮点转十进制的工作缓冲区）
#    速度  %f 比 %d 慢一个数量级，但日志每秒一条，感知不到。
#          F429 有 FPU 且已开 -mfloat-abi=hard，慢的只是数制转换，不是运算。
#
#  ★ 这个文件 CubeMX 不会重生成（它只管 cmake/stm32cubemx/、Core/、Drivers/），
#    所以放在这里改一次就永久有效。
#
#  ★ target_link_options 必须写在 add_executable() 之后才生效。
#    本文件 add_executable 在第 35 行，位置没问题。
#
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
    -u _printf_float
)


# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # LVGL v8.3：用户区 2.5 定义的静态库
    # ★ 静态库有依赖顺序要求：lvgl 依赖 stm32cubemx，所以排在它后面
    lvgl

    # libm：上面 -u _printf_float 拉进来的浮点 printf 依赖它
    # ★ 写 m，不要写 -lm。CMake 会自己加 -l，写成 -lm 会变成 -l-lm
    m

    # Add user defined libraries
)
