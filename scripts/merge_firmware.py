# PlatformIO post-build script: merge bootloader + partitions + app into one .bin
# Usage: pio run -t merge -e supermini

Import("env")

import subprocess
from os.path import join


def merge_firmware(source, target, env):
    build_dir = env.subst("$BUILD_DIR")
    progname = env.subst("${PROGNAME}")
    esptool = join(env.PioPlatform().get_package_dir("tool-esptoolpy"), "esptool.py")
    merged = join(build_dir, "firmware-merged.bin")
    board = env.BoardConfig()
    # Use the same images and offsets as PlatformIO's upload target.
    images = [*env["FLASH_EXTRA_IMAGES"],
              (env.subst("$ESP32_APP_OFFSET"), join(build_dir, f"{progname}.bin"))]

    cmd = [
        env.subst("$PYTHONEXE"),
        esptool,
        "--chip",
        board.get("build.mcu"),
        "merge_bin",
        "-o",
        merged,
        "--flash_mode",
        "keep",
        "--flash_freq",
        "keep",
        "--flash_size",
        board.get("upload.flash_size"),
    ]
    for offset, path in images:
        cmd.extend((env.subst(str(offset)), env.subst(str(path))))
    print(f"Merging flash image -> {merged}")
    subprocess.run(cmd, check=True)


env.AddCustomTarget(
    name="merge",
    dependencies="${BUILD_DIR}/${PROGNAME}.bin",
    actions=env.Action(merge_firmware, "Merging flash image for web flasher"),
    title="Merge firmware",
    description="Create firmware-merged.bin (bootloader + partitions + app)",
)
