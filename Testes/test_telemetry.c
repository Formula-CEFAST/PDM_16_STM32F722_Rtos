/* Escreve em stdout um pacote com valores conhecidos. O test_telemetry.py confere. */

#include "telemetry_packet.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    static const Telemetry_Data data = {
        .shortToVbat = 0x05, .uptimeMs = 0x12345678, .vddaMv = 3300, .mcuTempDeciC = -125,
        .swCurrent = {{101, 102}, {201, 202}, {301, 302}, {401, 4095}},
        .swVoltage = {11, 12, 13, 14}, .swTemp = {21, 22, 23, 24},
        .sw5 = {51, 52, 53, 54}, .sw6 = {61, 62, 63, 64}, .sensorCurrent = 1234,
        .spareMv = {1001, 1002, 1003, 1004}, .pwmPercent = {1, 25, 50, 75, 100},
        .pins = 0x41, .canOut = 0x82, .canPwm = {0, 10, 20, 30, 40, 50, 60, 100},
        .adc1Rejected = 7, .adc2Overruns = 65535,
        .protection = {{0, 0, 0, 0, 0}, {3 | TELEMETRY_NO_READING, 255, 1000, 4095, 650},
                       {1, 2, 3, 4, 5}, {4, 3, 4, 2000, 65535}},
    };
    uint8_t output[TELEMETRY_PAYLOAD_SIZE + 4];

    memset(output, 0xA5, sizeof(output));
    Telemetry_Encode(&data, output);
    for (size_t i = TELEMETRY_PAYLOAD_SIZE; i < sizeof(output); ++i)
        assert(output[i] == 0xA5);     /* nao passou do fim */
    assert(output[TELEMETRY_PAYLOAD_SIZE - 1] == 0xFF);
    for (size_t i = 0; i < TELEMETRY_PAYLOAD_SIZE; ++i)
        printf("%02x", output[i]);
    return 0;
}
