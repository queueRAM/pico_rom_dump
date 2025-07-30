#include <hardware/gpio.h>
#include <pico/error.h>
#include <stdio.h>
#include <pico/stdlib.h>

#define EMBEDDED_CLI_IMPL
#include "embedded_cli.h"

// print out the results as read
#define PRINT_RESULTS

// default length to read
#define kMaxAddr 0x8000

// buffer for read data before printing
#define kBufferCount 16
static uint8_t buffer[kBufferCount];

static inline uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static void _cliWriteChar([[maybe_unused]] EmbeddedCli *cli, char c)
{
    putchar(c);
}

static void cliHello([[maybe_unused]] EmbeddedCli *cli, char *args, void *context)
{
    printf("Hello,");
    const uint16_t tokenCount = embeddedCliGetTokenCount(args);
    for (uint i = 1; i < tokenCount; i++) {
        printf(" %s", embeddedCliGetToken(args, i));
    }
    printf("\r\n");
}

int main()
{
    // keep GP0-1 for UART. if routing UART to USB CDC, could start at GP0
    // U = UART
    // O = output
    // I = input
    // L = LED
    // 3322|2222|2222|1111|1111|11  |    |
    // 1098|7654|3210|9876|5432|1098|7654|3210
    // ----|----|----|----|----|----|----|----
    // ...I|IIL.|.III|IIOO|OOOO|OOOO|OOOO|OOUU
    const uint32_t outMask = 0x0003FFFC; // A0..14,/OE = GP2..GP17
    const uint32_t inMask  = 0x1C7C0000; // D0..4 = GP18..22, D5..7 = GP26-28

    // init status LED (GP25 on Pico boards)
    const uint LED_PIN = PICO_DEFAULT_LED_PIN;
    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);

    // init stdio (either USB CDC or UART, depending on CMake config)
    stdio_init_all();

    // init GPIO outputs
    gpio_init_mask(outMask);
    gpio_set_dir_out_masked(outMask);
    // init GPIO inputs
    gpio_init_mask(inMask);
    gpio_set_dir_in_masked(inMask);

    // GP26..28 need to be set to GPIO inputs since they are muxed with ADC
    gpio_set_input_enabled(26, true);
    gpio_set_input_enabled(27, true);
    gpio_set_input_enabled(28, true);

    // flush UART buffer
    while (getchar_timeout_us(0) != PICO_ERROR_TIMEOUT) {
    }

    EmbeddedCli *cli = embeddedCliNewDefault();
    cli->writeChar = _cliWriteChar;
    CliCommandBinding helloBinding = {
        "hello",
        "Print hello message",
        true,
        NULL,
        cliHello
    };
    embeddedCliAddBinding(cli, helloBinding);

    for (;;) {
        int bufferCount = 0;
        uint32_t baseAddr = 0;
        uint32_t addr = baseAddr;
        uint32_t lastUpper = 0xffff;
        while (baseAddr < kMaxAddr) {
            uint32_t newUpper = (baseAddr >> 8) & 0xff;
            // toggle LED every 256 bytes
            if (newUpper != lastUpper) {
                gpio_put(LED_PIN, newUpper & 0x1);
                lastUpper = newUpper;
            }
            const uint32_t maxCount = min_u32(kBufferCount, kMaxAddr - baseAddr);
            for (uint32_t i = 0; i < maxCount; i++) {
                uint32_t oe = 0;
                uint32_t outVal = ((oe << 15 ) | addr) << 2; // OE low, starts GP2
                gpio_put_masked(0x03FFFC, outVal);
                sleep_us(1); // TODO: OE->output propagation delay ≈ 200ns?

                uint32_t inVal = gpio_get_all();
                // lower 5 = GP18..22, upper 3 = GP26-28
                uint32_t dataVal = ((inVal & 0x1C000000) >> (26-5)) | ((inVal & 0x007C0000) >> 18);
                addr++;

                buffer[bufferCount] = (uint8_t)dataVal;
                bufferCount++;
                if (bufferCount == maxCount) {
#ifdef PRINT_RESULTS
                    printf("%04x:", baseAddr);
                    for (int b = 0; b < maxCount; b+=2) {
                        printf(" %02x%02x", buffer[b], buffer[b+1]);
                    }
                    printf("\r\n");
#endif
                    bufferCount = 0;
                    baseAddr = addr;
                }
            }
        }

        int waitForCommand = 1;
        embeddedCliProcess(cli);
        while (waitForCommand) {
            int c = stdio_getchar_timeout_us(0);
            // 10Hz blink
            gpio_xor_mask(1 << LED_PIN);
            sleep_ms(100);
            if (c != PICO_ERROR_TIMEOUT) {
                embeddedCliReceiveChar(cli, c);
                embeddedCliProcess(cli);
            }
        }
    }
}
