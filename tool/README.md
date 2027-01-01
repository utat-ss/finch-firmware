## Finch Mission Operations Testing Scripts

`csptool.py`: Interactive tool to send CSP packets to the OBC (replacement for pican.py). Uses SocketCAN by default; pass `--uart /dev/ttyUSB0` to use CSP over UART, and `--node 2` to talk to the payload instead of the OBC.

`image_reciever.py`: Receives one camera frame from the payload over UART and saves it as raw 320x240 YUYV (`output.yuv`). Only needs `pyserial`.

Dependencies:
- [`cubesat-space-protocol-py`](https://pypi.org/project/cubesat-space-protocol-py/): native Python implementation of CSP (imported as `csp_py`), requires Python 3.12+
- [`python-can`](https://pypi.org/project/python-can/): SocketCAN access
- [`pyserial`](https://pypi.org/project/pyserial/): only needed for `--uart`

```sh
pip install cubesat-space-protocol-py python-can pyserial
```

`uart_i2c_bridge/`: Raspberry Pi Pico firmware that runs I2C transactions received over UART.
