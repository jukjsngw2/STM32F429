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
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_tasks.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_touch_cal.c
    ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/app_retarget.c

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

    # ---- BSP 芯片级：与引脚无关的器件驱动 ----
    # ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/l3gd20/src/l3gd20.c
    # ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Components/ili9341/src/ili9341.c

    # ---- BSP 工具层 ----
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Framework/Src/fps_probe.c
)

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
    ${CMAKE_CURRENT_SOURCE_DIR}/BSP/Framework/Inc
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

    # libm：上面 -u _printf_float 拉进来的浮点 printf 依赖它
    # ★ 写 m，不要写 -lm。CMake 会自己加 -l，写成 -lm 会变成 -l-lm
    m

    # Add user defined libraries
)
