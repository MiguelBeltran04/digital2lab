// INTERFAZ MEDICA 128x64: PANEL PULSO / SPO2 EST / TEMP OBJ
// Se conserva el algoritmo original de MAX30102, MLX90614 y buzzer.
// ZYBO Z7-10 / VITIS 2025.2 - V10 interfaz limpia, algoritmo BPM/SpO2 de V8 + MLX90614.
// Las mediciones todavia NO estan validadas clinicamente.
// La cifra de SpO2 sigue siendo DEMOSTRATIVA, SIN CALIBRACION CLINICA.
// No cambia configuracion, lectura FIFO, filtro, ni algoritmo de BPM.
// Codigo experimental: no sustituye validacion de BPM y SpO2 con referencia.
// Si hay fallo: OLED muestra codigo, muestra e indices W/O/R de la FIFO.
// Mantener un solo main() en la aplicacion.

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "xparameters.h"
#include "xiic.h"
#include "xil_printf.h"
#include "sleep.h"
#include "xgpio.h"


// ------------------------------------------------------------------
// DIRECCIONES BASE I2C (AXI IIC 0 -> MAX30102 | AXI IIC 1 -> OLED | AXI IIC 2 -> MLX90614)
// ------------------------------------------------------------------
#if defined(XPAR_AXI_IIC_0_BASEADDR)
    #define MAX30102_IIC_BASEADDR XPAR_AXI_IIC_0_BASEADDR
#else
    #define MAX30102_IIC_BASEADDR XPAR_XIIC_0_BASEADDR
#endif

#if defined(XPAR_AXI_IIC_1_BASEADDR)
    #define OLED_IIC_BASEADDR     XPAR_AXI_IIC_1_BASEADDR
#else
    #define OLED_IIC_BASEADDR     XPAR_XIIC_1_BASEADDR
#endif

#if defined(XPAR_AXI_IIC_2_BASEADDR)
    #define TEMP_IIC_BASEADDR     XPAR_AXI_IIC_2_BASEADDR
#else
    #define TEMP_IIC_BASEADDR     XPAR_XIIC_2_BASEADDR
#endif

#define MAX30102_I2C_ADDR    0x57
#define SAMPLES_NUM          400    // 8 segundos a 50 muestras/segundo
#define SAMPLE_RATE_HZ       50     // El sensor genera las muestras a 50 Hz

// Registros del MAX30102
#define REG_FIFO_WR_PTR      0x04
#define REG_OVF_COUNTER      0x05
#define REG_FIFO_RD_PTR      0x06
#define REG_FIFO_DATA        0x07
#define REG_FIFO_CONFIG      0x08
#define REG_MODE_CONFIG      0x09
#define REG_SPO2_CONFIG      0x0A
#define REG_LED1_PA          0x0C
#define REG_LED2_PA          0x0D

// Configuracion MLX90614 (SMBus / I2C)
#define MLX90614_I2C_ADDR    0x5A
#define MLX90614_REG_TOBJ1   0x07
#define TEMP_INVALID         (-9999)

static uint8_t active_oled_addr = 0x3C;

// ------------------------------------------------------------------
// DRIVER DEL BUZZER (Máquina de estados no bloqueante, por milisegundos)
// ------------------------------------------------------------------
#if defined(XPAR_AXI_GPIO_0_DEVICE_ID)
    #define BUZZER_DEVICE_ID XPAR_AXI_GPIO_0_DEVICE_ID
#elif defined(XPAR_GPIO_0_DEVICE_ID)
    #define BUZZER_DEVICE_ID XPAR_GPIO_0_DEVICE_ID
#else
    #define BUZZER_DEVICE_ID 0
#endif

#define BUZZER_CHANNEL   1
#define BUZZER_PIN_MASK  0x01

static XGpio GpioBuzzer;

typedef enum {
    BUZZ_OFF,
    BUZZ_CONSTANT,
    BUZZ_SUCCESS,       // Pitido inicial de medio segundo
    BUZZ_WAIT_GAP,      // Pausa entre éxito y patrón de BPM
    BUZZ_BPM_PATTERN    // Patrón de pitidos según BPM
} BuzzerState;

static BuzzerState buzz_state = BUZZ_OFF;
static int buzz_beeps_to_do = 0;
static int buzz_beeps_done = 0;
static int buzz_is_on = 0;
static uint32_t buzz_timer_ms = 0;

#define BUZZ_SUCCESS_MS  500  // 0.5s
#define BUZZ_GAP_MS      330  // 0.33s
#define BUZZ_ON_MS       200  // 0.2s
#define BUZZ_OFF_MS      200  // 0.2s

int Buzzer_Init() {
    int Status = XGpio_Initialize(&GpioBuzzer, BUZZER_DEVICE_ID);
    if (Status != XST_SUCCESS) return -1;
    XGpio_SetDataDirection(&GpioBuzzer, BUZZER_CHANNEL, ~BUZZER_PIN_MASK);
    XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, 0);
    return 0;
}

void Buzzer_SetConstant(int enable) {
    if (enable) {
        buzz_state = BUZZ_CONSTANT;
        XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, BUZZER_PIN_MASK);
    } else {
        if (buzz_state == BUZZ_CONSTANT) {
            buzz_state = BUZZ_OFF;
            XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, 0);
        }
    }
}

void Buzzer_TriggerPattern(int bpm) {
    buzz_state = BUZZ_SUCCESS;
    XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, BUZZER_PIN_MASK);
    buzz_timer_ms = 0;
    buzz_is_on = 1;
    buzz_beeps_done = 0;

    // Asignación de pitidos requeridos
    if (bpm >= 70 && bpm <= 80) {
        buzz_beeps_to_do = 1;
    } else if ((bpm >= 60 && bpm < 70) || (bpm > 80 && bpm <= 90)) {
        buzz_beeps_to_do = 2;
    } else if (bpm > 90 && bpm <= 110) {
        buzz_beeps_to_do = 3;
    } else if (bpm > 110) {
        buzz_beeps_to_do = 4;
    } else {
        buzz_beeps_to_do = 2; // Por defecto para menores a 60
    }
}

// Se ejecutará repetidamente pasándole los milisegundos de espera
void Buzzer_Update(uint32_t elapsed_ms) {
    if (buzz_state == BUZZ_OFF || buzz_state == BUZZ_CONSTANT) return;

    buzz_timer_ms += elapsed_ms;

    if (buzz_state == BUZZ_SUCCESS) {
        if (buzz_timer_ms >= BUZZ_SUCCESS_MS) {
            XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, 0);
            buzz_is_on = 0;
            buzz_timer_ms = 0;
            buzz_state = BUZZ_WAIT_GAP;
        }
    } else if (buzz_state == BUZZ_WAIT_GAP) {
        if (buzz_timer_ms >= BUZZ_GAP_MS) {
            if (buzz_beeps_to_do > 0) {
                XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, BUZZER_PIN_MASK);
                buzz_is_on = 1;
                buzz_timer_ms = 0;
                buzz_state = BUZZ_BPM_PATTERN;
            } else {
                buzz_state = BUZZ_OFF;
            }
        }
    } else if (buzz_state == BUZZ_BPM_PATTERN) {
        if (buzz_is_on) {
            if (buzz_timer_ms >= BUZZ_ON_MS) {
                XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, 0);
                buzz_is_on = 0;
                buzz_timer_ms = 0;
                buzz_beeps_done++;
                if (buzz_beeps_done >= buzz_beeps_to_do) {
                    buzz_state = BUZZ_OFF;
                }
            }
        } else {
            if (buzz_timer_ms >= BUZZ_OFF_MS) {
                XGpio_DiscreteWrite(&GpioBuzzer, BUZZER_CHANNEL, BUZZER_PIN_MASK);
                buzz_is_on = 1;
                buzz_timer_ms = 0;
            }
        }
    }
}


// ------------------------------------------------------------------
// TABLA DE FUENTE ASCII 5x7 PARA PANTALLA OLED
// ------------------------------------------------------------------
static const uint8_t font5x7[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, // Espacio (32)
    {0x00, 0x00, 0x5F, 0x00, 0x00}, // !
    {0x00, 0x07, 0x00, 0x07, 0x00}, // "
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, // #
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, // $
    {0x23, 0x13, 0x08, 0x64, 0x62}, // %
    {0x36, 0x49, 0x55, 0x22, 0x50}, // &
    {0x00, 0x05, 0x03, 0x00, 0x00}, // '
    {0x00, 0x1C, 0x22, 0x41, 0x00}, // (
    {0x00, 0x41, 0x22, 0x1C, 0x00}, // )
    {0x08, 0x2A, 0x1C, 0x2A, 0x08}, // *
    {0x08, 0x08, 0x3E, 0x08, 0x08}, // +
    {0x00, 0x50, 0x30, 0x00, 0x00}, // ,
    {0x08, 0x08, 0x08, 0x08, 0x08}, // -
    {0x00, 0x60, 0x60, 0x00, 0x00}, // .
    {0x20, 0x10, 0x08, 0x04, 0x02}, // /
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, // 0
    {0x00, 0x42, 0x7F, 0x40, 0x00}, // 1
    {0x42, 0x61, 0x51, 0x49, 0x46}, // 2
    {0x21, 0x41, 0x45, 0x4B, 0x31}, // 3
    {0x18, 0x14, 0x12, 0x7F, 0x10}, // 4
    {0x27, 0x45, 0x45, 0x45, 0x39}, // 5
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, // 6
    {0x01, 0x71, 0x09, 0x05, 0x03}, // 7
    {0x36, 0x49, 0x49, 0x49, 0x36}, // 8
    {0x06, 0x49, 0x49, 0x29, 0x1E}, // 9
    {0x00, 0x36, 0x36, 0x00, 0x00}, // :
    {0x00, 0x56, 0x36, 0x00, 0x00}, // ;
    {0x00, 0x08, 0x14, 0x22, 0x41}, // <
    {0x14, 0x14, 0x14, 0x14, 0x14}, // =
    {0x41, 0x22, 0x14, 0x08, 0x00}, // >
    {0x02, 0x01, 0x51, 0x09, 0x06}, // ?
    {0x32, 0x49, 0x79, 0x41, 0x3E}, // @
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, // A
    {0x7F, 0x49, 0x49, 0x49, 0x36}, // B
    {0x3E, 0x41, 0x41, 0x41, 0x22}, // C
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, // D
    {0x7F, 0x49, 0x49, 0x49, 0x41}, // E
    {0x7F, 0x09, 0x09, 0x01, 0x01}, // F
    {0x3E, 0x41, 0x41, 0x45, 0x3A}, // G
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, // H
    {0x00, 0x41, 0x7F, 0x41, 0x00}, // I
    {0x20, 0x40, 0x41, 0x3F, 0x01}, // J
    {0x7F, 0x08, 0x14, 0x22, 0x41}, // K
    {0x7F, 0x40, 0x40, 0x40, 0x40}, // L
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, // M
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, // N
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, // O
    {0x7F, 0x09, 0x09, 0x09, 0x06}, // P
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, // Q
    {0x7F, 0x09, 0x19, 0x29, 0x46}, // R
    {0x46, 0x49, 0x49, 0x49, 0x31}, // S
    {0x01, 0x01, 0x7F, 0x01, 0x01}, // T
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, // U
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, // V
    {0x7F, 0x20, 0x18, 0x20, 0x7F}, // W
    {0x63, 0x14, 0x08, 0x14, 0x63}, // X
    {0x03, 0x04, 0x78, 0x04, 0x03}, // Y
    {0x61, 0x51, 0x49, 0x45, 0x43}  // Z
};

// ------------------------------------------------------------------
// DRIVER OLED SSD1306 (axi_iic_1)
// ------------------------------------------------------------------
int OLED_WriteCmd(uint8_t cmd) {
    uint8_t buf[2] = {0x00, cmd};
    uint32_t sent = XIic_Send(OLED_IIC_BASEADDR, active_oled_addr, buf, 2, XIIC_STOP);
    return (sent == 2) ? 0 : -1;
}

int OLED_WriteData(uint8_t data) {
    uint8_t buf[2] = {0x40, data};
    uint32_t sent = XIic_Send(OLED_IIC_BASEADDR, active_oled_addr, buf, 2, XIIC_STOP);
    return (sent == 2) ? 0 : -1;
}

void OLED_SetCursor(uint8_t page, uint8_t column) {
    OLED_WriteCmd(0xB0 + page);
    OLED_WriteCmd(0x00 + (column & 0x0F));
    OLED_WriteCmd(0x10 + ((column >> 4) & 0x0F));
}

void OLED_Clear() {
    for (uint8_t page = 0; page < 8; page++) {
        OLED_SetCursor(page, 0);
        for (uint8_t col = 0; col < 128; col++) {
            OLED_WriteData(0x00);
        }
    }
}

int OLED_Init() {
    usleep(100000);
    if (OLED_WriteCmd(0xAE) != 0) return -1;
    OLED_WriteCmd(0x20);
    OLED_WriteCmd(0x02);
    OLED_WriteCmd(0xB0);
    OLED_WriteCmd(0xC8);
    OLED_WriteCmd(0x00);
    OLED_WriteCmd(0x10);
    OLED_WriteCmd(0x40);
    OLED_WriteCmd(0x81);
    OLED_WriteCmd(0xFF);
    OLED_WriteCmd(0xA1);
    OLED_WriteCmd(0xA6);
    OLED_WriteCmd(0xA8);
    OLED_WriteCmd(0x3F);
    OLED_WriteCmd(0xA4);
    OLED_WriteCmd(0xD3);
    OLED_WriteCmd(0x00);
    OLED_WriteCmd(0xD5);
    OLED_WriteCmd(0xF0);
    OLED_WriteCmd(0xD9);
    OLED_WriteCmd(0x22);
    OLED_WriteCmd(0xDA);
    OLED_WriteCmd(0x12);
    OLED_WriteCmd(0xDB);
    OLED_WriteCmd(0x20);
    OLED_WriteCmd(0x8D);
    OLED_WriteCmd(0x14);
    OLED_WriteCmd(0xAF);

    OLED_Clear();
    return 0;
}

void OLED_PrintChar(char c, uint8_t page, uint8_t column) {
    if (c < 32 || c > 90) c = 32;
    OLED_SetCursor(page, column);
    for (uint8_t i = 0; i < 5; i++) {
        OLED_WriteData(font5x7[c - 32][i]);
    }
    OLED_WriteData(0x00);
}

void OLED_PrintString(const char *str, uint8_t page, uint8_t column) {
    while (*str) {
        OLED_PrintChar(*str, page, column);
        column += 6;
        if (column > 122) break;
        str++;
    }
}

static void OLED_PrintCentered(const char *s, uint8_t page) {
    size_t length = strlen(s);
    if (length > 21u) length = 21u;
    uint8_t column = (uint8_t)((128u - (unsigned)length * 6u) / 2u);
    OLED_PrintString(s, page, column);
}

static void OLED_PrintBig(const char *s, uint8_t page, uint8_t column) {
    if (page > 6) return;
    while (*s && column <= 116) {
        uint8_t upper[6] = {0}, lower[6] = {0};
        unsigned char ch = (unsigned char)*s++;
        if (ch < 32u || ch > 90u) ch = 32u;
        const uint8_t *glyph = font5x7[ch - 32u];
        for (unsigned x = 0; x < 5; ++x) {
            for (unsigned y = 0; y < 7; ++y) {
                if ((glyph[x] & (1u << y)) != 0u) {
                    unsigned dy = 2u * y;
                    if (dy < 8u) upper[x] |= (uint8_t)(3u << dy);
                    else lower[x] |= (uint8_t)(3u << (dy - 8u));
                }
            }
        }
        OLED_SetCursor(page, column);
        for (unsigned x = 0; x < 6; ++x) {
            OLED_WriteData(upper[x]);
            OLED_WriteData(upper[x]);
        }
        OLED_SetCursor((uint8_t)(page + 1u), column);
        for (unsigned x = 0; x < 6; ++x) {
            OLED_WriteData(lower[x]);
            OLED_WriteData(lower[x]);
        }
        column = (uint8_t)(column + 12u);
    }
}

static void OLED_PrintBigCentered(const char *s, uint8_t page) {
    size_t length = strlen(s);
    if (length > 10u) length = 10u;
    unsigned width = (unsigned)length * 12u;
    uint8_t col = (uint8_t)((128u - width) / 2u);
    OLED_PrintBig(s, page, col);
}

// ------------------------------------------------------------------
// SENSOR DE TEMPERATURA MLX90614 (axi_iic_2)
// ------------------------------------------------------------------
static int MLX90614_ReadObjTempTenths(void) {
    uint8_t reg = MLX90614_REG_TOBJ1;
    uint8_t buf[3] = {0};

    // SMBus requiere Repeated Start entre la escritura del comando y la lectura
    if (XIic_Send(TEMP_IIC_BASEADDR, MLX90614_I2C_ADDR,
                  &reg, 1, XIIC_REPEATED_START) != 1) {
        return TEMP_INVALID;
    }
    if (XIic_Recv(TEMP_IIC_BASEADDR, MLX90614_I2C_ADDR,
                  buf, 3, XIIC_STOP) != 3) {
        return TEMP_INVALID;
    }

    uint16_t raw = ((uint16_t)buf[1] << 8) | (uint16_t)buf[0];

    // Bit 15 indica bandera de error interno del MLX90614
    if (raw & 0x8000) {
        return TEMP_INVALID;
    }

    double temp_c = ((double)raw * 0.02) - 273.15;
    if (temp_c < -40.0 || temp_c > 125.0) {
        return TEMP_INVALID;
    }

    return (int)(temp_c * 10.0 + ((temp_c >= 0.0) ? 0.5 : -0.5));
}

static void FormatTempLine(char *buf, size_t size, int temp_tenths) {
    if (temp_tenths == TEMP_INVALID) {
        snprintf(buf, size, "TEMP: SIN SENSOR");
    } else if (temp_tenths < 0) {
        int abs_t = -temp_tenths;
        snprintf(buf, size, "TEMP: -%d.%d C", abs_t / 10, abs_t % 10);
    } else {
        snprintf(buf, size, "TEMP: %d.%d C", temp_tenths / 10, temp_tenths % 10);
    }
}

// ------------------------------------------------------------------
// MAX30102
// ------------------------------------------------------------------
#define REG_PART_ID          0xFF
#define MAX30102_PART_ID    0x15
#define POLL_WAIT_US        3000
#define MAX_POLLS_PER_SAMPLE 120
#define MAX_PEAKS           32
#define FIRST_USEFUL_SAMPLE 30
#define MIN_BEAT_SAMPLES    18
#define MAX_BEAT_SAMPLES    75

static uint32_t raw_red[SAMPLES_NUM];
static uint32_t raw_ir[SAMPLES_NUM];
static double filt_red[SAMPLES_NUM];
static double filt_ir[SAMPLES_NUM];
static int peak_indices[MAX_PEAKS];
static int spo2_peak_indices[MAX_PEAKS];
static int spo2_peak_count = 0;

typedef struct {
    int reason;
    int peaks;
    int intervals;
    int accepted;
    int ac_pp;
    int rms;
} BPM_Diagnostics;
static BPM_Diagnostics bpm_diag;
static double robust_magnitudes[SAMPLES_NUM - FIRST_USEFUL_SAMPLE];

static uint8_t fifo_wr_ultimo = 0;
static uint8_t fifo_ovf_ultimo = 0;
static uint8_t fifo_rd_ultimo = 0;

static int MAX30102_WriteReg(uint8_t reg, uint8_t value) {
    uint8_t data[2] = {reg, value};
    return (XIic_Send(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                      data, 2, XIIC_STOP) == 2) ? 0 : -1;
}

static int MAX30102_ReadReg(uint8_t reg, uint8_t *value) {
    if (XIic_Send(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                  &reg, 1, XIIC_REPEATED_START) != 1) return -1;
    if (XIic_Recv(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                  value, 1, XIIC_STOP) != 1) return -1;
    return 0;
}

static int MAX30102_ResetFIFO(void) {
    if (MAX30102_WriteReg(REG_FIFO_WR_PTR, 0) != 0) return -1;
    if (MAX30102_WriteReg(REG_OVF_COUNTER, 0) != 0) return -1;
    if (MAX30102_WriteReg(REG_FIFO_RD_PTR, 0) != 0) return -1;
    return 0;
}

static int MAX30102_Init(void) {
    uint8_t id = 0;
    if (MAX30102_ReadReg(REG_PART_ID, &id) != 0 || id != MAX30102_PART_ID)
        return -1;

    if (MAX30102_WriteReg(REG_MODE_CONFIG, 0x40) != 0) return -1;
    usleep(50000);

    if (MAX30102_WriteReg(REG_FIFO_CONFIG, 0x0F) != 0) return -1;
    if (MAX30102_WriteReg(REG_SPO2_CONFIG, 0x23) != 0) return -1;
    if (MAX30102_WriteReg(REG_LED1_PA, 0x24) != 0) return -1;
    if (MAX30102_WriteReg(REG_LED2_PA, 0x24) != 0) return -1;
    if (MAX30102_ResetFIFO() != 0) return -1;
    if (MAX30102_WriteReg(REG_MODE_CONFIG, 0x03) != 0) return -1;
    return 0;
}

#define ERR_STATUS_TX   (-11)
#define ERR_STATUS_RX   (-12)
#define ERR_FIFO_TX     (-13)
#define ERR_FIFO_RX     (-14)
#define ERR_FIFO_OVF    (-15)
#define ERR_NO_DATA     (-16)
#define ERR_RESET_BAD   (-17)
#define ERR_MODE_WRITE  (-18)

static int MAX30102_ReadFIFOStatus(uint8_t *wr, uint8_t *ovf, uint8_t *rd) {
    uint8_t reg = REG_FIFO_WR_PTR;
    uint8_t info[3];
    if (XIic_Send(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                  &reg, 1, XIIC_REPEATED_START) != 1) return ERR_STATUS_TX;
    if (XIic_Recv(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                  info, 3, XIIC_STOP) != 3) return ERR_STATUS_RX;
    *wr  = info[0] & 0x1F;
    *ovf = info[1] & 0x1F;
    *rd  = info[2] & 0x1F;
    fifo_wr_ultimo = *wr;
    fifo_ovf_ultimo = *ovf;
    fifo_rd_ultimo = *rd;
    return 0;
}

static int MAX30102_StartWindow(void) {
    uint8_t wr = 0, ovf = 0, rd = 0;
    if (MAX30102_WriteReg(REG_MODE_CONFIG, 0x80) != 0) return ERR_MODE_WRITE;
    usleep(5000);
    if (MAX30102_ResetFIFO() != 0) return ERR_RESET_BAD;
    int rc = MAX30102_ReadFIFOStatus(&wr, &ovf, &rd);
    if (rc != 0) return rc;
    if (wr != 0 || ovf != 0 || rd != 0) return ERR_RESET_BAD;
    if (MAX30102_WriteReg(REG_MODE_CONFIG, 0x03) != 0) return ERR_MODE_WRITE;
    return 0;
}

static int MAX30102_GetFreshSample(uint32_t *red, uint32_t *ir) {
    uint8_t wr = 0, rd = 0, ovf = 0;
    for (int attempt = 0; attempt < MAX_POLLS_PER_SAMPLE; ++attempt) {
        
        // -------------------------------------------------------------
        // LLAMADA AL BUZZER: Pasamos los 3ms que dura la espera del usleep
        // -------------------------------------------------------------
        Buzzer_Update(3); 
        
        int e = MAX30102_ReadFIFOStatus(&wr, &ovf, &rd);
        if (e != 0) return e;
        if (wr != rd) {
            uint8_t reg = REG_FIFO_DATA;
            uint8_t data[6];
            if (XIic_Send(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                          &reg, 1, XIIC_REPEATED_START) != 1) return ERR_FIFO_TX;
            if (XIic_Recv(MAX30102_IIC_BASEADDR, MAX30102_I2C_ADDR,
                          data, 6, XIIC_STOP) != 6) return ERR_FIFO_RX;
            *red = (((uint32_t)data[0] << 16) |
                    ((uint32_t)data[1] << 8) | data[2]) & 0x03FFFF;
            *ir  = (((uint32_t)data[3] << 16) |
                    ((uint32_t)data[4] << 8) | data[5]) & 0x03FFFF;
            return 0;
        }
        if (ovf != 0) return ERR_FIFO_OVF;
        usleep(POLL_WAIT_US); // Retardo de 3000 microsegundos (3ms)
    }
    return ERR_NO_DATA;
}

static double FilterSignal(const uint32_t *raw, double *out) {
    const double dt = 1.0 / (double)SAMPLE_RATE_HZ;
    const double rc_high = 1.0 / (2.0 * 3.141592653589793 * 0.4);
    const double rc_low  = 1.0 / (2.0 * 3.141592653589793 * 5.0);
    const double alpha = rc_high / (rc_high + dt);
    const double beta  = dt / (rc_low + dt);
    double sum = 0.0;
    double previous_x = (double)raw[0];
    double highpass = 0.0;
    double lowpass = 0.0;

    for (int i = 0; i < SAMPLES_NUM; ++i) {
        double x = (double)raw[i];
        sum += x;
        highpass = alpha * (highpass + x - previous_x);
        previous_x = x;
        lowpass += beta * (highpass - lowpass);
        out[i] = lowpass;
    }
    return sum / (double)SAMPLES_NUM;
}

static void OLED_Message(const char *line1, const char *line2) {
    OLED_Clear();
    OLED_PrintString("SIGNOS VITALES", 0, 16);
    OLED_PrintString(line1, 3, 0);
    OLED_PrintString(line2, 5, 0);
}

static double SquareRootPositive(double value) {
    if (value <= 0.0) return 0.0;
    double estimate = (value >= 1.0) ? value : 1.0;
    for (int n = 0; n < 60; ++n) {
        double next = 0.5 * (estimate + value / estimate);
        if (next == estimate) break;
        estimate = next;
    }
    return estimate;
}

static int CalculateBPM(const double *signal, double dc_ir) {
    double max_positive = 0.0, max_negative = 0.0, total_sq = 0.0;
    double minimum = signal[FIRST_USEFUL_SAMPLE];
    double maximum = minimum;
    spo2_peak_count = 0;
    bpm_diag.reason = 0;
    bpm_diag.peaks = 0;
    bpm_diag.intervals = 0;
    bpm_diag.accepted = 0;
    bpm_diag.ac_pp = 0;
    bpm_diag.rms = 0;

    for (int i = FIRST_USEFUL_SAMPLE; i < SAMPLES_NUM; ++i) {
        double v = signal[i];
        if (v > max_positive) max_positive = v;
        if (-v > max_negative) max_negative = -v;
        if (v < minimum) minimum = v;
        if (v > maximum) maximum = v;
        total_sq += v * v;
    }
    bpm_diag.ac_pp = (int)((maximum - minimum) + 0.5);
    double mean_square = total_sq / (double)(SAMPLES_NUM - FIRST_USEFUL_SAMPLE);
    bpm_diag.rms = (int)(SquareRootPositive(mean_square) + 0.5);
    
    double min_relative_signal = dc_ir * 0.0006;
    if (mean_square < 35.0 * 35.0 ||
        mean_square < min_relative_signal * min_relative_signal) {
        bpm_diag.reason = 1;
        return 0;
    }

    double *magnitudes = robust_magnitudes;
    const int useful_count = SAMPLES_NUM - FIRST_USEFUL_SAMPLE;
    for (int i = 0; i < useful_count; ++i) {
        double v = signal[i + FIRST_USEFUL_SAMPLE];
        magnitudes[i] = (v < 0.0) ? -v : v;
    }
    
    for (int gap = useful_count / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < useful_count; ++i) {
            double v = magnitudes[i];
            int j = i;
            while (j >= gap && magnitudes[j - gap] > v) {
                magnitudes[j] = magnitudes[j-gap];
                j -= gap;
            }
            magnitudes[j] = v;
        }
    }
    double typical_amplitude = magnitudes[(useful_count * 65) / 100];
    double threshold = 0.45 * typical_amplitude;
    double min_threshold = dc_ir * 0.0003;
    if (min_threshold < 35.0) min_threshold = 35.0;
    if (threshold < min_threshold) threshold = min_threshold;

    int best_peak_count = 0;
    int best_ibi_count = 0;
    int best_accepted = 0;
    int best_bpm = 0;
    for (int polarity = 0; polarity < 2; ++polarity) {
        double sign = (polarity == 0) ? 1.0 : -1.0;
        int peak_count = 0;
        for (int i = FIRST_USEFUL_SAMPLE + 2; i < SAMPLES_NUM - 2; ++i) {
            double v = sign * signal[i];
            if (v < threshold || v <= sign*signal[i-1] ||
                v <= sign*signal[i-2] || v < sign*signal[i+1] ||
                v < sign*signal[i+2]) continue;
            if (peak_count > 0 && i - peak_indices[peak_count-1] < MIN_BEAT_SAMPLES) {
                if (v > sign * signal[peak_indices[peak_count-1]])
                    peak_indices[peak_count-1] = i;
                continue;
            }
            if (peak_count < MAX_PEAKS) peak_indices[peak_count++] = i;
        }
        if (peak_count > best_peak_count) best_peak_count = peak_count;
        if (peak_count < 4) continue;

        int intervals[MAX_PEAKS], count = 0;
        for (int k = 1; k < peak_count; ++k) {
            int d = peak_indices[k] - peak_indices[k-1];
            if (d >= MIN_BEAT_SAMPLES && d <= MAX_BEAT_SAMPLES) intervals[count++] = d;
        }
        if (count > best_ibi_count) best_ibi_count = count;
        if (count < 3) continue;
        for (int i = 1; i < count; ++i) {
            int v = intervals[i], j = i-1;
            while (j >= 0 && intervals[j] > v) {
                intervals[j+1] = intervals[j];
                --j;
            }
            intervals[j+1] = v;
        }
        double median = (count % 2) ? (double)intervals[count/2] :
                 0.5*((double)intervals[count/2-1] + (double)intervals[count/2]);
        int accepted = 0;
        double sum = 0.0;
        for (int i = 0; i < count; ++i) {
            double delta = (double)intervals[i] - median;
            if (delta < 0.0) delta = -delta;
            if (delta / median <= 0.20) {
                accepted++;
                sum += (double)intervals[i];
            }
        }
        if (accepted > best_accepted) {
            spo2_peak_count = peak_count;
            for (int q = 0; q < peak_count; ++q) spo2_peak_indices[q] = peak_indices[q];
            best_accepted = accepted;
            best_ibi_count = count;
            best_peak_count = peak_count;
            if (accepted >= 3 && accepted * 2 >= count) {
                best_bpm = (int)(60.0 * (double)SAMPLE_RATE_HZ /
                             (sum / (double)accepted) + 0.5);
            }
        }
    }
    bpm_diag.peaks = best_peak_count;
    bpm_diag.intervals = best_ibi_count;
    bpm_diag.accepted = best_accepted;

    if ((maximum - minimum) > dc_ir * 0.35) { bpm_diag.reason = 6; return 0; }
    if (best_peak_count < 4) { bpm_diag.reason = 2; return 0; }
    if (best_ibi_count < 3) { bpm_diag.reason = 3; return 0; }
    if (best_accepted < 3 || best_accepted*2 < best_ibi_count) { bpm_diag.reason = 4; return 0; }
    if (best_bpm < 40 || best_bpm > 167) { bpm_diag.reason = 5; return 0; }
    return best_bpm;
}

typedef struct {
    int reason;
    int r_milli;
    unsigned long dc_red;
    unsigned long dc_ir;
    unsigned long ac_red;
    unsigned long ac_ir;
    int corr_pct;
    int r_a_milli;
    int r_b_milli;
    int beat_r_milli;
    int beat_dev_pct;
    int beat_total;
    int beat_ok;
} SpO2_Diagnostics;
static SpO2_Diagnostics spo2_diag;

// ===== V15: continuidad de visualizacion de SpO2 =====
// Cada ventana contiene 400 muestras a 50 Hz (~8 s).
// Se conserva como maximo la ultima estimacion valida durante 2 ventanas
// fallidas consecutivas. EN PANTALLA SE INDICA QUE ES ANTERIOR.
// NO se usa este dato retenido para las alarmas ni para decidir calidad.
#define SPO2_MAX_REUSE_WINDOWS  2u

static int last_spo2_valid_tenths = -1;
static unsigned spo2_reuse_windows = 0u;
static int spo2_is_previous = 0;

static void SpO2_ClearHistory(void) {
    last_spo2_valid_tenths = -1;
    spo2_reuse_windows = 0u;
    spo2_is_previous = 0;
}

static int SpO2_SelectDisplayValue(int measured_tenths) {
    spo2_is_previous = 0;
    if (measured_tenths >= 0 && measured_tenths <= 1000) {
        last_spo2_valid_tenths = measured_tenths;
        spo2_reuse_windows = 0u;
        return measured_tenths;
    }
    if (last_spo2_valid_tenths >= 0 &&
        spo2_reuse_windows < SPO2_MAX_REUSE_WINDOWS) {
        ++spo2_reuse_windows;
        spo2_is_previous = 1;
        return last_spo2_valid_tenths;
    }
    SpO2_ClearHistory();
    return -1;
}

static int EstimateSpO2Tenths(double dc_red, double dc_ir, int bpm) {
    spo2_diag.reason = 0; spo2_diag.r_milli = 0;
    spo2_diag.dc_red = (dc_red >= 0.0) ? (unsigned long)(dc_red + 0.5) : 0;
    spo2_diag.dc_ir  = (dc_ir  >= 0.0) ? (unsigned long)(dc_ir + 0.5) : 0;
    spo2_diag.ac_red = 0; spo2_diag.ac_ir = 0; spo2_diag.corr_pct = 0;
    spo2_diag.r_a_milli = 0; spo2_diag.r_b_milli = 0; spo2_diag.beat_r_milli = 0;
    spo2_diag.beat_dev_pct = 0; spo2_diag.beat_total = 0; spo2_diag.beat_ok = 0;

    if (dc_red < 10000.0 || dc_ir < 10000.0) { spo2_diag.reason = 1; return -1; }
    double red_power = 0.0, ir_power = 0.0;
    for (int i = FIRST_USEFUL_SAMPLE; i < SAMPLES_NUM; ++i) {
        red_power += filt_red[i] * filt_red[i];
        ir_power  += filt_ir[i]  * filt_ir[i];
    }
    int N = SAMPLES_NUM - FIRST_USEFUL_SAMPLE;
    spo2_diag.ac_red = (unsigned long)(SquareRootPositive(red_power / (double)N) + 0.5);
    spo2_diag.ac_ir  = (unsigned long)(SquareRootPositive(ir_power  / (double)N) + 0.5);

    if (red_power <= 0.0) { spo2_diag.reason = 2; return -1; }
    if (ir_power  <= 0.0) { spo2_diag.reason = 3; return -1; }

    double mean_fr = 0.0, mean_fi = 0.0;
    for (int i = FIRST_USEFUL_SAMPLE; i < SAMPLES_NUM; ++i) {
        mean_fr += filt_red[i]; mean_fi += filt_ir[i];
    }
    mean_fr /= (double)N; mean_fi /= (double)N;
    double cov = 0.0, p_r = 0.0, p_i = 0.0;
    for (int i = FIRST_USEFUL_SAMPLE; i < SAMPLES_NUM; ++i) {
        double dr = filt_red[i] - mean_fr;
        double di = filt_ir[i] - mean_fi;
        cov += dr * di; p_r += dr * dr; p_i += di * di;
    }
    if (p_r > 1e-20 && p_i > 1e-20) {
        double corr = cov / SquareRootPositive(p_r * p_i);
        if (corr > 1.0) corr = 1.0;
        if (corr < -1.0) corr = -1.0;
        spo2_diag.corr_pct = (int)(corr * 100.0 + ((corr >= 0.0) ? 0.5 : -0.5));
    }

    double R = SquareRootPositive(red_power / ir_power) * dc_ir / dc_red;
    if (R < 0.0 || R > 100.0) { spo2_diag.reason = 4; return -1; }
    spo2_diag.r_milli = (int)(R * 1000.0 + 0.5);
    if (spo2_diag.corr_pct < 75) { spo2_diag.reason = 6; return -1; }
    
    if (bpm < 40 || bpm > 167 || spo2_peak_count < 6) { spo2_diag.reason = 7; return -1; }
    double ratios[MAX_PEAKS];
    int cycle_centers[MAX_PEAKS];
    int count = 0;
    const double expected_period = 60.0 * (double)SAMPLE_RATE_HZ / (double)bpm;
    for (int k = 1; k < spo2_peak_count && count < MAX_PEAKS; ++k) {
        int start = spo2_peak_indices[k-1];
        int end = spo2_peak_indices[k];
        int n = end-start;
        if (start < FIRST_USEFUL_SAMPLE || end >= SAMPLES_NUM || n < 18 || n > 75) continue;
        if ((double)n < 0.70 * expected_period || (double)n > 1.30 * expected_period) continue;
        double max_r = filt_red[start], min_r = filt_red[start];
        double max_i = filt_ir[start], min_i = filt_ir[start];
        double dc_r = 0.0, dc_i = 0.0;
        for (int j = start; j < end; ++j) {
            if (filt_red[j] > max_r) max_r = filt_red[j];
            if (filt_red[j] < min_r) min_r = filt_red[j];
            if (filt_ir[j] > max_i) max_i = filt_ir[j];
            if (filt_ir[j] < min_i) min_i = filt_ir[j];
            dc_r += (double)raw_red[j];
            dc_i += (double)raw_ir[j];
        }
        dc_r /= (double)n; dc_i /= (double)n;
        double ac_r = max_r-min_r, ac_i = max_i-min_i;
        if (dc_r < 10000.0 || dc_i < 10000.0) continue;
        double frac_r=ac_r/dc_r, frac_i=ac_i/dc_i;
        if (frac_r < 0.001 || frac_i < 0.001 || frac_r > 0.20 || frac_i > 0.20) continue;
        double ratio = frac_r/frac_i;
        if (ratio < 0.05 || ratio > 4.0) continue;
        ratios[count] = ratio;
        cycle_centers[count] = (start+end)/2;
        count++;
    }
    spo2_diag.beat_total = count;
    if (count < 5) { spo2_diag.reason = 7; return -1; }
    double sorted[MAX_PEAKS];
    for (int i=0;i<count;i++) sorted[i]=ratios[i];
    for (int i=1;i<count;i++) {
        double v=sorted[i]; int j=i-1;
        while (j>=0 && sorted[j]>v) { sorted[j+1]=sorted[j]; j--; }
        sorted[j+1]=v;
    }
    double r_med = (count & 1) ? sorted[count/2] : 0.5*(sorted[count/2-1]+sorted[count/2]);
    spo2_diag.beat_r_milli = (int)(r_med*1000.0+0.5);
    double dev[MAX_PEAKS];
    int accepted=0;
    for (int i=0;i<count;i++) {
        double d=ratios[i]-r_med;
        if (d<0.0) d=-d;
        dev[i]=d;
        if (d <= 0.25*r_med) accepted++;
    }
    spo2_diag.beat_ok=accepted;
    for (int i=1;i<count;i++) {
        double v=dev[i]; int j=i-1;
        while (j>=0 && dev[j]>v) { dev[j+1]=dev[j]; j--; }
        dev[j+1]=v;
    }
    double mad=(count&1) ? dev[count/2] : 0.5*(dev[count/2-1]+dev[count/2]);
    spo2_diag.beat_dev_pct = (int)(100.0*mad/r_med+0.5);
    // V15: permitir 70% (antes 75%) sin relajar el minimo de 5 ciclos,
    // la desviacion mediana (<=15%) ni la coherencia entre mitades.
    if (accepted < 5 || accepted*10 < count*7 || spo2_diag.beat_dev_pct > 15) {
        spo2_diag.reason = 7; return -1;
    }
    double first[MAX_PEAKS], second[MAX_PEAKS];
    int nfirst=0,nsecond=0;
    int half=(SAMPLES_NUM+FIRST_USEFUL_SAMPLE)/2;
    for (int i=0;i<count;i++) {
        double d=ratios[i]-r_med;
        if (d<0) d=-d;
        if (d > 0.25*r_med) continue;
        if (cycle_centers[i]<half) first[nfirst++]=ratios[i];
        else second[nsecond++]=ratios[i];
    }
    if (nfirst < 2 || nsecond < 2) { spo2_diag.reason=8; return -1; }
    for (int group=0;group<2;group++) {
        double *a = (group==0) ? first : second;
        int cnt=(group==0) ? nfirst : nsecond;
        for (int i=1;i<cnt;i++) {
            double v=a[i]; int j=i-1;
            while (j>=0 && a[j]>v) {a[j+1]=a[j]; j--;}
            a[j+1]=v;
        }
        double med=(cnt&1) ? a[cnt/2] : 0.5*(a[cnt/2-1]+a[cnt/2]);
        if (group==0) spo2_diag.r_a_milli=(int)(med*1000.0+0.5);
        else spo2_diag.r_b_milli=(int)(med*1000.0+0.5);
    }
    double r1=(double)spo2_diag.r_a_milli/1000.0;
    double r2=(double)spo2_diag.r_b_milli/1000.0;
    double temporal_delta=r1-r2;
    if (temporal_delta<0.0) temporal_delta=-temporal_delta;
    if (temporal_delta > 0.20*r_med) {spo2_diag.reason=8; return -1;}
    if (r_med < 0.20 || r_med > 1.50) { spo2_diag.reason=4; return -1; }
    double spo2 = 110.0 - 25.0*r_med;
    if (spo2 < 70.0 || spo2 > 100.0) {spo2_diag.reason=5; return -1;}
    return (int)(spo2*10.0+0.5);
}

// ------------------------------------------------------------------
// PANEL MEDICO 128x64 PARA OLED SSD1306
// Dibujado a 1 bit/pixel, sin cambiar los calculos ni la adquisicion.
// La pantalla indica SpO2 estimada y temperatura superficial (objeto).
// ------------------------------------------------------------------
#define PANEL_W 128
#define PANEL_H 64
#define PANEL_CHUNK 32
static uint8_t panel_fb[PANEL_W * PANEL_H / 8];

static void Panel_Pixel(int x, int y) {
    if (x < 0 || x >= PANEL_W || y < 0 || y >= PANEL_H) return;
    panel_fb[(y / 8) * PANEL_W + x] |= (uint8_t)(1u << (y % 8));
}

static void Panel_HLine(int x0, int x1, int y) {
    for (int x = x0; x <= x1; ++x) Panel_Pixel(x, y);
}

static void Panel_VLine(int x, int y0, int y1) {
    for (int y = y0; y <= y1; ++y) Panel_Pixel(x, y);
}

// Dibuja letras ASCII de nuestra fuente 5x7 a escala 1 o 2.
// Su ancho incluye el espaciado: 6*escala pixeles por caracter.
static void Panel_Text(int x, int y, const char *s, int escala) {
    for (; *s; ++s) {
        unsigned char ch = (unsigned char)*s;
        if (ch < 32u || ch > 90u) ch = ' ';
        const uint8_t *glyph = font5x7[ch - 32u];
        for (int gx = 0; gx < 5; ++gx) {
            for (int gy = 0; gy < 7; ++gy) {
                if (!(glyph[gx] & (1u << gy))) continue;
                for (int dx = 0; dx < escala; ++dx) {
                    for (int dy = 0; dy < escala; ++dy) {
                        Panel_Pixel(x + gx*escala + dx, y + gy*escala + dy);
                    }
                }
            }
        }
        x += 6 * escala;
    }
}

// Un solo envio de pantalla por cada pagina y bloque de 32 columnas.
// Aprovecha el modo direccionamiento por paginas que configura OLED_Init().
static int Panel_Flush(void) {
    uint8_t data[PANEL_CHUNK + 1];
    data[0] = 0x40;
    for (uint8_t page = 0; page < 8u; ++page) {
        OLED_SetCursor(page, 0);
        for (int x = 0; x < PANEL_W; x += PANEL_CHUNK) {
            memcpy(&data[1], &panel_fb[(int)page * PANEL_W + x], PANEL_CHUNK);
            if (XIic_Send(OLED_IIC_BASEADDR, active_oled_addr,
                          data, sizeof(data), XIIC_STOP) != sizeof(data)) {
                return -1;
            }
        }
    }
    return 0;
}

// Interfaz tipo monitor: pulso y SpO2 arriba; temperatura grande abajo.
static void OLED_Spo2Diagnostic(int bpm, int spo2_tenths, int temp_tenths) {
    char val[16];
    memset(panel_fb, 0, sizeof(panel_fb));

    // Franja superior y un trazo de ECG decorativo.
    Panel_Text(5, 1, "SIGNOS VITALES", 1);
    Panel_HLine(2, 125, 10);
    Panel_HLine(94, 101, 5);
    Panel_HLine(102, 104, 4);
    Panel_VLine(105, 2, 7);
    Panel_VLine(107, 1, 8);
    Panel_HLine(109, 125, 5);

    // Dos paneles superiores con sus unidades.
    Panel_VLine(64, 11, 39);
    Panel_Text(5, 13, "PULSO", 1);
    Panel_Text(72, 13, spo2_is_previous ? "SPO2 ANT" : "SPO2 EST", 1);

    if (bpm > 0 && bpm <= 999) {
        snprintf(val, sizeof(val), "%d", bpm);
        Panel_Text((bpm >= 100) ? 5 : 11, 23, val, 2);
    } else {
        Panel_Text(11, 23, "--", 2);
    }
    Panel_Text(43, 29, "BPM", 1);

    if (spo2_tenths >= 0 && spo2_tenths <= 1000) {
        if (spo2_tenths == 1000) {
            Panel_Text(80, 23, "100", 2);
        } else {
            snprintf(val, sizeof(val), "%d.%d", spo2_tenths / 10,
                     spo2_tenths % 10);
            Panel_Text(72, 23, val, 2);
        }
    } else {
        Panel_Text(72, 23, "--.-", 2);
    }
    Panel_Text(121, 30, "%", 1);

    // Tercer panel: temperatura medida a distancia (superficial).
    Panel_HLine(2, 125, 40);
    Panel_VLine(79, 41, 63);
    Panel_Text(5, 43, "TEMP OBJ", 1);
    Panel_Text(85, 43, "ESTADO", 1);
    if (temp_tenths != TEMP_INVALID &&
        temp_tenths >= -400 && temp_tenths <= 1250) {
        int abs_t = (temp_tenths < 0) ? -temp_tenths : temp_tenths;
        snprintf(val, sizeof(val), "%s%d.%d",
                 temp_tenths < 0 ? "-" : "", abs_t / 10, abs_t % 10);
        Panel_Text(5, 49, val, 2);
    } else {
        Panel_Text(11, 49, "--.-", 2);
    }
    Panel_Text(70, 55, "C", 1);

    // Estado de disponibilidad: "SPO2 ANT" significa ultimo valor valido,
    // NO una nueva lectura. No representa estado clinico.
    if (spo2_is_previous) {
        Panel_Text(80, 54, "ANTERIOR", 1);
    } else if (spo2_tenths < 0) {
        Panel_Text(80, 54, "SIN SPO2", 1);
    } else {
        Panel_Text(85, 54, (temp_tenths != TEMP_INVALID) ? "PPG OK" : "REVISAR", 1);
    }

    (void)Panel_Flush();
}

static void OLED_UnstableDiagnostic(double dc_ir, int temp_tenths) {
    char line[24];
    OLED_Clear();
    OLED_PrintCentered("SIGNOS VITALES", 0);
    OLED_PrintCentered((bpm_diag.reason == 6) ? "REVISE EL DEDO" : "SENAL INESTABLE", 3);
    OLED_PrintCentered("MANTENGA EL DEDO", 5);
    OLED_PrintCentered("QUIETO", 6);
    FormatTempLine(line, sizeof(line), temp_tenths);
    OLED_PrintCentered(line, 7);
    xil_printf("BPM invalid reason=%d IR=%lu RMS=%d AC=%d peaks=%d ibis=%d accepted=%d TEMPx10=%d\r\n",
               bpm_diag.reason, (unsigned long)(dc_ir + 0.5), bpm_diag.rms,
               bpm_diag.ac_pp, bpm_diag.peaks, bpm_diag.intervals, bpm_diag.accepted,
               temp_tenths);
}

static void OLED_ReadError(int error, int sample_index) {
    char msg[24];
    OLED_Clear();
    OLED_PrintString("ERROR LECTURA", 0, 0);
    if (error == ERR_STATUS_TX)      strcpy(msg, "E11 ESTADO TX");
    else if (error == ERR_STATUS_RX) strcpy(msg, "E12 ESTADO RX");
    else if (error == ERR_FIFO_TX)   strcpy(msg, "E13 DATOS TX");
    else if (error == ERR_FIFO_RX)   strcpy(msg, "E14 DATOS RX");
    else if (error == ERR_FIFO_OVF)  strcpy(msg, "E15 FIFO LLENA");
    else if (error == ERR_NO_DATA)   strcpy(msg, "E16 SIN DATOS");
    else if (error == ERR_RESET_BAD) strcpy(msg, "E17 RESET FIFO");
    else if (error == ERR_MODE_WRITE)strcpy(msg, "E18 MODO SENSOR");
    else                            strcpy(msg, "E99 DESCONOCIDO");
    OLED_PrintString(msg, 2, 0);
    sprintf(msg, "MUESTRA %d", sample_index);
    OLED_PrintString(msg, 4, 0);
    sprintf(msg, "W:%u O:%u R:%u", (unsigned)fifo_wr_ultimo,
            (unsigned)fifo_ovf_ultimo, (unsigned)fifo_rd_ultimo);
    OLED_PrintString(msg, 6, 0);
}


int main(void) {
    int previous_bpm = 0;

    // Inicializar Buzzer y encender en estado de error/sin dedo
    Buzzer_Init();
    Buzzer_SetConstant(1);

    OLED_Init();
    OLED_Message("INICIALIZANDO", "SENSOR MAX30102");
    xil_printf("Prueba BPM 50 Hz - MAX30102 + MLX90614 con Buzzer Integrado\r\n");

    while (MAX30102_Init() != 0) {
        OLED_Message("ERROR I2C / ID", "REVISE EL SENSOR");
        usleep(1000000);
    }
    OLED_Message("COLOQUE EL DEDO", "ESPERE 8 SEG.");

    while (1) {
        int start_rc = MAX30102_StartWindow();
        if (start_rc != 0) {
            OLED_ReadError(start_rc, 0);
            previous_bpm = 0;
            SpO2_ClearHistory(); // No conservar datos tras un error de adquisicion.
            usleep(3000000);
            MAX30102_Init();
            continue;
        }

        int read_error = 0;
        int failed_at = 0;
        for (int i = 0; i < SAMPLES_NUM; ++i) {
            int rc = MAX30102_GetFreshSample(&raw_red[i], &raw_ir[i]);
            if (rc != 0) {
                read_error = rc;
                failed_at = i;
                break;
            }
        }
        if (read_error != 0) {
            MAX30102_WriteReg(REG_MODE_CONFIG, 0x80);
            OLED_ReadError(read_error, failed_at);
            xil_printf("MAX30102: error=%d muestra=%d\r\n", read_error, failed_at);
            previous_bpm = 0;
            SpO2_ClearHistory(); // No conservar datos tras un error de adquisicion.
            usleep(2500000);
            if (MAX30102_Init() != 0) {
                OLED_Message("ERROR I2C / ID", "REVISE EL SENSOR");
                usleep(1500000);
            }
            continue;
        }

        MAX30102_WriteReg(REG_MODE_CONFIG, 0x80);

        double dc_red = FilterSignal(raw_red, filt_red);
        double dc_ir = FilterSignal(raw_ir, filt_ir);

        // Sin dedo -> Activa pitido constante
        if (dc_ir < 15000.0 || dc_ir > 245000.0) {
            OLED_Message("COLOQUE EL DEDO", "EN EL SENSOR");
            Buzzer_SetConstant(1); 
            previous_bpm = 0;
            SpO2_ClearHistory(); // No mostrar SpO2 antigua sin dedo.
            continue;
        } else {
            // Apaga el pitido constante preventivamente en caso de que detecte un dedo pero la señal sea inestable
            if (buzz_state == BUZZ_CONSTANT) Buzzer_SetConstant(0);
        }

        int temp_tenths = MLX90614_ReadObjTempTenths();

        int bpm = CalculateBPM(filt_ir, dc_ir);
        if (bpm == 0) {
            OLED_UnstableDiagnostic(dc_ir, temp_tenths);
            previous_bpm = 0;
            SpO2_ClearHistory(); // Sin pulso fiable, descartar el valor previo.
            continue;
        }

        // La SpO2 debe usar el BPM de ESTA ventana, no el BPM suavizado
        // contra la ventana anterior (los picos vienen de ESTA ventana).
        int bpm_current_window = bpm;
        if (previous_bpm != 0) {
            bpm = (int)(0.55 * (double)bpm + 0.45 * (double)previous_bpm + 0.5);
        }
        previous_bpm = bpm;

        // Éxito: Activa el pitido inicial de 0.5 seg y luego el patrón por BPM
        Buzzer_TriggerPattern(bpm);

        int spo2_measured_tenths = EstimateSpO2Tenths(dc_red, dc_ir, bpm_current_window);
        int spo2_display_tenths = SpO2_SelectDisplayValue(spo2_measured_tenths);
        OLED_Spo2Diagnostic(bpm, spo2_display_tenths, temp_tenths);
        xil_printf("BPM=%d SPO2_medx10=%d SPO2_pantx10=%d ANTERIOR=%d TEMPx10=%d RMS_R=%d RB=%d C=%d COR=%d J=%d/%d V=%d R1=%d R2=%d\r\n",
                   bpm, spo2_measured_tenths, spo2_display_tenths, spo2_is_previous,
                   temp_tenths, spo2_diag.r_milli, spo2_diag.beat_r_milli,
                   spo2_diag.reason, spo2_diag.corr_pct, spo2_diag.beat_ok,
                   spo2_diag.beat_total, spo2_diag.beat_dev_pct,
                   spo2_diag.r_a_milli, spo2_diag.r_b_milli);
    }
}
