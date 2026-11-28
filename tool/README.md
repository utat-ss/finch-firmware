## Finch Mission Operations Testing Scripts

`csptool.py`: Interactive tool to send CSP packets to the OBC (replacement for pican.py). Includes the `dfu` commands for uploading firmware over CAN (see [doc/flatsat.md](../doc/flatsat.md#firmware-updates-over-can)).

`sign_image.py`: Signs a `zephyr.bin` built outside of the `apps/obc` sysbuild (e.g. a Zephyr sample) for MCUboot, so it can be uploaded with `csptool.py`.
