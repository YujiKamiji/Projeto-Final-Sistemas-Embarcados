Import("env")

# Keep the FreeRTOS port and linker-selected runtime libraries on the same ABI.
fpu_flags = ["-mfpu=fpv4-sp-d16", "-mfloat-abi=softfp"]
env.AppendUnique(ASFLAGS=fpu_flags, CCFLAGS=fpu_flags, LINKFLAGS=fpu_flags)
