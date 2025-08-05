#include <stdio.h>
#include <stdlib.h>

#include <hardware/gpio.h>
#include <pico/error.h>
#include <pico/stdlib.h>

#define EMBEDDED_CLI_IMPL
#include "embedded_cli.h"

// buffer for read data before printing
#define kBufferCount (32*1024)
static uint8_t gBufferROM[kBufferCount];

static const uint kPinLED = PICO_DEFAULT_LED_PIN;

#define kOutputPinStart 2
#define kInputPinStart 18
#define kOutputMask (0xffff << kOutputPinStart)

static inline uint32_t min_u32(uint32_t a, uint32_t b)
{
    return a < b ? a : b;
}

static void _cliWriteChar([[maybe_unused]] EmbeddedCli *cli, char c)
{
    putchar(c);
}

typedef struct {
    uint baseAddr;
    uint length;
    uint bytesPerRow;
    uint propDelay;
    uint rawHex;
} dump_parameter;

// default dump parameters
static const dump_parameter kDefaultParameters = {
    .baseAddr = 0x0000,
    .length = 0x8000,
    .bytesPerRow = 16,
    .propDelay = 1, // TODO: CE->output propagation delay ≈ 200ns?
    .rawHex = 0,
};

static void dumpROM(const dump_parameter *param, uint8_t *buffer)
{
    uint baseAddr = param->baseAddr;
    for (uint offset = 0; offset < param->length; offset++) {
        if ((offset & 0xFF) == 0) {
            gpio_xor_mask(1 << kPinLED);
        }
        const uint addr = baseAddr + offset;
        uint32_t ce = 0;
        uint32_t outVal = ((ce << 15) | addr) << kOutputPinStart; // CE low, starts GP2
        gpio_put_masked(kOutputMask, outVal);
        sleep_us(param->propDelay);

        uint32_t inVal = gpio_get_all();
        // lower 5 = GP18..22, upper 3 = GP26-28
        uint32_t dataVal = ((inVal & 0x1C000000) >> (26-5)) | ((inVal & 0x007C0000) >> kInputPinStart);
        buffer[offset] = (uint8_t)dataVal;
    }

    if (param->bytesPerRow > 0) {
        uint curOffset = 0;
        while (curOffset < param->length) {
            uint32_t curCount = min_u32(param->bytesPerRow, param->length - curOffset);
            if (!param->rawHex) {
                printf("%04x:", baseAddr + curOffset);
            }
            for (uint b = 0; b < curCount; b+=2) {
                uint idx = curOffset + b;
                printf(" %02x%02x", buffer[idx], buffer[idx+1]);
                if ((idx & 0xFF) == 0) {
                    gpio_xor_mask(1 << kPinLED);
                }
            }
            if (!param->rawHex) {
                printf("  ");
                for (uint b = 0; b < curCount; b++) {
                    uint idx = curOffset + b;
                    uint8_t c = buffer[idx];
                    if (c >= 0x20 && c <= 0x7E) {
                        putchar(c);
                    } else {
                        putchar('.');
                    }
                }
            }
            curOffset += curCount;
            printf("\r\n");
        }
    }
}

static void cliTest([[maybe_unused]] EmbeddedCli *cli, char *args, void *context)
{
    printf("Test args:");
    const uint16_t tokenCount = embeddedCliGetTokenCount(args);
    for (uint i = 1; i <= tokenCount; i++) {
        printf(" \"%s\"", embeddedCliGetToken(args, i));
    }
    printf("\r\n");
}

static void cliDump([[maybe_unused]] EmbeddedCli *cli, char *args, void *context)
{
    dump_parameter param = kDefaultParameters;
    uint *tokens[] = {&param.baseAddr, &param.length, &param.bytesPerRow, &param.propDelay, &param.rawHex};
    const uint16_t tokenCount = embeddedCliGetTokenCount(args);
    const uint tokensToParse = min_u32(tokenCount, count_of(tokens));
    for (uint i = 0; i < tokensToParse; i++) {
        *tokens[i] = strtoul(embeddedCliGetToken(args, i+1), NULL, 0);
    }
    if (param.length > sizeof(gBufferROM)) {
        printf("Error length too long, truncating to 0x%x\r\n", sizeof(gBufferROM));
        param.length = sizeof(gBufferROM);
    }
    dumpROM(&param, gBufferROM);
}

static void initializeGPIO(void)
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
    const uint32_t outMask = kOutputMask; // A0..14,/CE = GP2..GP17
    const uint32_t inMask  = 0x1C7C0000; // D0..4 = GP18..22, D5..7 = GP26-28

    // init status LED (GP25 on Pico boards)
    gpio_init(kPinLED);
    gpio_set_dir(kPinLED, GPIO_OUT);

    // init GPIO outputs
    gpio_init_mask(outMask);
    gpio_set_dir_out_masked(outMask);
    // init GPIO inputs
    gpio_init_mask(inMask);
    gpio_set_dir_in_masked(inMask);

    // GP26..28 need to be set to GPIO inputs since they are muxed with ADC
    for (uint gp = 26; gp <= 28; gp++) {
        gpio_set_input_enabled(gp, true);
    }
}

int main()
{
    // init stdio (either USB CDC or UART, depending on CMake config)
    stdio_init_all();

    initializeGPIO();

    EmbeddedCli *cli = embeddedCliNewDefault();
    cli->writeChar = _cliWriteChar;
    CliCommandBinding testBinding = {
        "test",
        "Print arguments",
        true,
        NULL,
        cliTest
    };
    embeddedCliAddBinding(cli, testBinding);
    CliCommandBinding dumpBinding = {
        "dump",
        "Dump ROM\r\n"
        "\tusage: dump [base addr] [length] [bytes per row] [prop. delay (us)] [raw hex]\r\n"
        "\texample: dump 0x100 0xf00 32 10",
        true,
        NULL,
        cliDump
    };
    embeddedCliAddBinding(cli, dumpBinding);

    // flush UART buffer
    while (getchar_timeout_us(0) != PICO_ERROR_TIMEOUT) {
    }

    embeddedCliProcess(cli);
    int cnt = 0;
    for (;;) {
        int c = stdio_getchar_timeout_us(0);
        // 2Hz blink
        // TODO: make timer or PWM based
        cnt++;
        if (cnt == 50) {
            cnt = 0;
            gpio_xor_mask(1 << kPinLED);
        }
        sleep_ms(10);
        if (c != PICO_ERROR_TIMEOUT) {
            embeddedCliReceiveChar(cli, c);
            embeddedCliProcess(cli);
        }
    }
}
