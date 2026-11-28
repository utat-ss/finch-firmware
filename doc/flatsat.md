# Flatsat Development Guide

This document provides instructions to start developing on the flatsat via the Raspberry Pi. Due to the storage limitations of the Pi, we build the image on the local machine and use `scp` to copy the built binary onto the pi. We then flash the binary from the pi onto the desired board.

## Prerequisites
This guide requires that you are able to build the firmware on your local machine. The instructions for building the firmware can be found in the [manual_setup.md](manual_setup.md) and [setup.md](setup.md) guides (As long as you have completed one of the two it's ok).

## Connecting to the pi

To connect to the pi, you first need to ask the current firmware team lead to add your SSH key to the pi and help you setup the VPN configuration. Once that is done, you can connect to the pi using the following command:

```bash
ssh utatpi@10.0.1.85
```

## Building the firmware

If you followed the manual setup, you should know how to build the firmware onto a `build` directory. If so, you can skip to the next section.

However, if you followed the regular setup guide, you cannot build the firmware the usual way because the build destination (`/build`) is in the docker container and not accessible from outside of the container. To build the firmware, you need to add a `-d /workspace/build` flag to your usual `west build` command. E.g.

```bash
west build --sysbuild -p always -b obc apps/obc -d /workspace/build
```

You should now be able to see a `build` directory in the root of the `finch-firmware` repository (outside of the docker container).

The OBC app runs under MCUboot, so it is built with `--sysbuild`. This produces:
- `build/merged.hex`: MCUboot and the signed OBC application. Flash this one over SWD.
- `build/obc/zephyr/zephyr.signed.bin`: the signed application on its own. Upload this one over CAN (see [Firmware updates over CAN](#firmware-updates-over-can)).

Flashing `build/obc/zephyr/zephyr.hex` on its own will not boot, since it is unsigned and does not contain MCUboot.

## Making your own user
To avoid conflicts and to allow you to customize your own development environment, **all developers should work from their own user rather than from `utatpi`**. To create a new user, do the following:

Create your user. Set a password when prompted. You can leave the other fields blank by just pressing enter:
```bash
sudo adduser <USERNAME>
```

Add the newly created user to the sudo group:
 ```bash
 sudo adduser <USERNAME> sudo
 ```

Switch to this new user:
```bash
sudo su <USERNAME>
```

Now next time you SSH onto the pi, you can directly log in to your user:
```bash
ssh <USERNAME>@10.0.1.85
```

We now setup the virtual environment and PyOCD support for the new user.

Create a Python virtual environment for the new user. This is where we will install PyOCD and other dependencies:
```bash
python3 -m venv venv
```

Enable the virtual environment:
```bash
source venv/bin/activate
```

Install PyOCD in the virtual environment:
```bash
pip3 install pyocd
```

To enable PyOCD support for the `stm32g431rbtx` and `stm32h753zitx` (the chips we are currently using. Feel free to include other chips as required), run the following:
```bash
pyocd pack install stm32g431rbtx stm32h753zitx
```

## Usage  

### Copying the built binary to the pi
To flash the firmware, we first need to copy the built binary from the local machine to the pi. We can use `scp` for this. The command is as follows (run from the root of the `finch-firmware` repository on your local machine):

```bash
scp build/zephyr/zephyr.hex <YOUR_USERNAME>@10.0.1.85:~/zephyr.hex
```

For the OBC, copy `build/merged.hex` instead (and use `merged.hex` in the flash command below):

```bash
scp build/merged.hex <YOUR_USERNAME>@10.0.1.85:~/merged.hex
```

Now on the pi, you should see the `zephyr.hex` file in your home directory. You can now flash this binary onto the desired board using PyOCD.

Make sure you are in the Python Virtual Environment (see the `source` command above).

### Flash
```bash
pyocd flash --target <TARGET> zephyr.hex
```

Where `<TARGET>` is the target board you want to flash. E.g. `stm32g431rbtx` or `stm32h753zitx`.

### Logs

To view the logs from the board, **do not** use `minicom` or `screen`, as only one user can use it at a time. Instead, we have defined systemd services that will copy the logs to files. You can read these log files at `/var/log/<BOARD_NAME>.log`. E.g. `/var/log/obc.log` for the OBC board. You can see the list of available log files by running `ls /var/log/`. To view the logs in real time, you can use the `tail` command:

```bash
tail -f /var/log/<BOARD_NAME>.log
```

### Debugging

To debug the firmware, we start a GDB server on the pi using PyOCD, and then connect to it using GDB from the local machine.

On the pi, run the following command to start the GDB server:

```bash
pyocd gdbserver --allow-remote
```

This will start a GDB server. Note the port number that the server is running on (default is 3333).

If you used the docker setup, open the container and run the following command from inside the container:

```bash
/zephyr-sdk/arm-zephyr-eabi/bin/arm-zephyr-eabi-gdb build/zephyr/zephyr.elf -ex "target remote 10.0.1.85:<PORT_NUMBER>"
```

If you are not, `zephyr-sdk` will be in a different directory, so adjust the path to `arm-zephyr-eabi-gdb` accordingly and run the same command.

For the OBC, the application ELF is at `build/obc/zephyr/zephyr.elf` (and MCUboot's at `build/mcuboot/zephyr/zephyr.elf`).

## Firmware updates over CAN

The OBC (STM32G431, 128 KB internal flash) is too small for dual-bank updates, so it uses MCUboot in swap-using-scratch mode with the upgrade slot on the external SST26 SPI flash:

| Region | Location | Size |
| --- | --- | --- |
| MCUboot | internal flash `0x08000000` | 32 KB |
| slot0 (running image) | internal flash `0x08008000` | 96 KB |
| littlefs | SPI flash `0x000000` | 7936 KB |
| slot1 (uploaded image) | SPI flash `0x7c0000` | 96 KB |
| scratch | SPI flash `0x7e0000` | 64 KB |

The DFU CSP service (port 11) writes an uploaded image into slot1. On the next reboot, MCUboot verifies the image signature and swaps slot0 and slot1. The swap can resume after a power loss. A "test" upgrade is reverted on the next reset unless the new image is confirmed, so a bad image that hangs or resets (e.g. through the watchdog) brings the old image back.

Using `tool/csptool.py` on the pi:
1. Copy `build/obc/zephyr/zephyr.signed.bin` to the pi.
2. `dfu upload`: give the path to the signed image and choose test (default) or permanent.
3. `reboot`: MCUboot swaps the images. The OBC is silent on CAN while it swaps.
4. `dfu status`: check the running version. A test image shows as not confirmed, with next boot swap `revert`.
5. `dfu confirm`: keep the new image. If you reboot without confirming, the old image comes back.

The image version comes from `apps/obc/VERSION`. Bump it so `dfu status` shows which image is running.

Other applications, such as Zephyr samples, can be uploaded the same way. Build them for MCUboot without sysbuild, then sign the binary with `tool/sign_image.py`:

```bash
west build -p always -b obc -d build-blinky ../zephyr/samples/basic/blinky -- -DCONFIG_BOOTLOADER_MCUBOOT=y
python3 tool/sign_image.py build-blinky/zephyr/zephyr.bin --version 0.0.1+0
```

Upload `build-blinky/zephyr/zephyr.signed.bin` as a test image (not permanent). An application without the DFU service can't be confirmed or receive another image over CAN, so reset the OBC to revert to the previous image.

Images are signed with the MCUboot development key (`root-ec-p256.pem`), which is public. Before flight, generate a private key with `python3 /bootloader/mcuboot/scripts/imgtool.py keygen -k finch.pem -t ecdsa-p256` (path inside the container), keep it out of the repository, and build with `west build --sysbuild -p always -b obc apps/obc -- -DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"/path/to/finch.pem\"`. MCUboot only accepts images signed with the key it was built with, so changing the key also requires reflashing MCUboot over SWD.