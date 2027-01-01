## UART to I2C bridge

Raspberry Pi Pico firmware that receives framed I2C transactions over UART, runs them on an
I2C bus, and replies with the result.

### Wiring

| Pico pin | Signal | Connect to |
|---|---|---|
| GP0 | UART TX | Host RX (Nucleo UART7: PE7, CN10 20) |
| GP1 | UART RX | Host TX (Nucleo UART7: PE8, CN10 18) |
| GP4 | I2C SDA | Device SDA |
| GP5 | I2C SCL | Device SCL |
| GND | Ground | Host and device ground |

UART is 115200 8N1 and I2C is 100 kHz, both at 3.3 V. The Pico's internal pull-ups are enabled
but weak; fit external ones (e.g. 4.7k) if the device board has none.

The bridge does not generate a camera clock. An OV7670 needs XCLK from elsewhere.

### Protocol

Every frame is `FA <payload> FB`. One request frame is one I2C transaction, ending in a STOP.

| Request | Payload |
|---|---|
| Write | address byte (R/W bit 0), then 1 to 31 data bytes |
| Read | address byte (R/W bit 1), then the number of bytes to read (1 to 32) |

The address byte is the 8-bit wire form: `42` to write and `43` to read a device at `0x21`.

Every request gets a reply: a status byte, followed by the data for a successful read. Wait for
it before sending the next request, because the bridge does not queue requests.

| Status | Meaning |
|---|---|
| `00` | OK |
| `01` | Device did not acknowledge |
| `02` | I2C bus timeout |
| `03` | Malformed request |

If a payload byte (in either direction) is `FA`, `FB` or `FC`, send `FC` followed by the byte
XOR `20`. For example, `FA` becomes `FC DA`.

### OV7670 examples

| Operation | Request | Reply |
|---|---|---|
| Write `80` to register `12` | `FA 42 12 80 FB` | `FA 00 FB` |
| Read register `0A`: select it | `FA 42 0A FB` | `FA 00 FB` |
| Read register `0A`: get one byte | `FA 43 01 FB` | `FA 00 76 FB` |

### Build and flash

    export PICO_SDK_PATH=/path/to/pico-sdk
    cmake -B build
    cmake --build build

This targets the Pico 2. For the original Pico, configure with `-DPICO_BOARD=pico`. If CMake
cannot find an installed picotool it downloads and builds one; to use an existing install instead,
add `-Dpicotool_DIR=/path/to/installed/picotool`.

Hold BOOTSEL while plugging in the Pico, then copy `build/uart_i2c_bridge.uf2` to the drive that
appears.
