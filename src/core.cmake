# melonDS's core (MELONDS). Its own CMakeLists.txt brings an interface, the DSi and debugging along, so its parts are added here;
# what that file sets for them is set here too.
set(m ${MELONDS}/src)
set(sources ARCodeFile.h AREngine.cpp ARM.cpp ARMInterpreter.cpp ARMInterpreter_ALU.cpp ARMInterpreter_Branch.cpp ARMInterpreter_LoadStore.cpp
  CP15.cpp CRC32.cpp DMA.cpp DMA_Timings.cpp FATIO.cpp FATStorage.cpp GBACart.cpp GBACartMotionPak.cpp GPU.cpp GPU_Soft.cpp GPU2D.cpp
  GPU2D_Soft.cpp GPU3D.cpp GPU3D_Soft.cpp GPU3D_Texcache.cpp Mic.cpp NDS.cpp NDSCart.cpp ROMList.cpp FreeBIOS.cpp RTC.cpp Savestate.cpp
  SPI.cpp SPI_Firmware.cpp SPU.cpp Utils.cpp Wifi.cpp WifiAP.cpp
  NDSCart/CartCommon.cpp NDSCart/CartRetail.cpp NDSCart/CartRetailNAND.cpp NDSCart/CartRetailIR.cpp NDSCart/CartRetailBT.cpp
  NDSCart/CartSD.cpp NDSCart/CartHomebrew.cpp NDSCart/CartR4.cpp
  fatfs/ff.c fatfs/ffsystem.c fatfs/ffunicode.c xxhash/xxhash.c blip-buf/blip_buf.c frontend/glad/glad.c
  GPU_OpenGL.cpp GPU2D_OpenGL.cpp GPU3D_OpenGL.cpp GPU3D_Compute.cpp GPU3D_TexcacheOpenGL.cpp OpenGLSupport.cpp
  ARM_InstrInfo.cpp ARMJIT.cpp ARMJIT_Memory.cpp ARMJIT_Global.cpp dolphin/CommonFuncs.cpp)
if(CMAKE_SYSTEM_PROCESSOR STREQUAL aarch64)
  set(architecture ARM64)
  list(APPEND sources dolphin/Arm64Emitter.cpp dolphin/MathUtil.cpp ARMJIT_A64/ARMJIT_Compiler.cpp ARMJIT_A64/ARMJIT_ALU.cpp
    ARMJIT_A64/ARMJIT_LoadStore.cpp ARMJIT_A64/ARMJIT_Branch.cpp ARMJIT_A64/ARMJIT_Linkage.S)
else()
  set(architecture x86_64)
  list(APPEND sources dolphin/x64ABI.cpp dolphin/x64CPUDetect.cpp dolphin/x64Emitter.cpp ARMJIT_x64/ARMJIT_Compiler.cpp
    ARMJIT_x64/ARMJIT_ALU.cpp ARMJIT_x64/ARMJIT_LoadStore.cpp ARMJIT_x64/ARMJIT_Branch.cpp ARMJIT_x64/ARMJIT_Linkage.S)
endif()
list(TRANSFORM sources PREPEND ${m}/)
add_library(core STATIC ${sources})
add_subdirectory(${m}/OpenGL_shaders OpenGL_shaders)
target_include_directories(core PUBLIC ${m} ${m}/fatfs ${CMAKE_CURRENT_SOURCE_DIR}/dsi)
target_include_directories(core PRIVATE ${CMAKE_BINARY_DIR})
file(WRITE ${CMAKE_BINARY_DIR}/version/version.h "#define MELONDS_VERSION_BASE \"\"\n")
target_include_directories(core PRIVATE ${CMAKE_BINARY_DIR}/version)
target_compile_definitions(core PUBLIC ARCHITECTURE_${architecture}=1 JIT_ENABLED OGLRENDERER_ENABLED
  MELONDS_GL_HEADER=<frontend/glad/glad.h>)
target_compile_options(core PUBLIC -fwrapv PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wno-invalid-offsetof> -w)
target_link_libraries(core PUBLIC Threads::Threads ${CMAKE_DL_LIBS} rt)
