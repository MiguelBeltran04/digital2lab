# Prototipo Médico de Evaluación de Cardio y Oxigenación (PROMECO).

## 1. Integrantes del Grupo

* **[Miguel Esteban Beltran Silva]** — Diseño en Vivado / Constraints `.xdc`
* **[Sebastian Camilo Ortegon Hernandez]** — Drivers I2C y adquisición de sensores (Vitis)
* **[Andres Jacobo Rojas Gonzales]** — Procesamiento de señal, OLED, pruebas y documentación

## Resumen del proyecto
PROMECO es un prototipo académico de monitoreo de signos vitales sobre la tarjeta Zybo Z7-10. El planteamiento presentado inicialmente contemplaba registrar ECG y SpO2, calcular frecuencia cardíaca y mostrar
información en una pantalla OLED con alertas sonoras y vibratorias. El desarrollo realizado ha priorizado la
fotopletismografía (PPG), la interfaz de usuario y una medición adicional de temperatura infrarroja.

---

## 1. Descripción del Problema y Objetivos

### Problemática y alcance
Se identifico como problematica la dificultad de acceder a equipos sencillos para observar signos
cardiorrespiratorios fuera de entornos hospitalarios. Se planteo que el seguimiento de SpO2 (Saturación de oxigeno en la sangre) y frecuencia cardíaca podría llegar a
favorecer una observación preventiva, especialmente en contextos con recursos limitados.

### Objetivo principal
Diseñar e implementar un sistema de monitoreo de signos vitales en tiempo real sobre
la tarjeta FPGA Zybo Z7, que adquiera las señales de electrocardiograma (ECG) y de saturación de oxígeno
(SpO2), las filtre y calcule los parámetros fisiológicos, para mostrarlos en una pantalla y activar alertas sonoras y
por vibración ante valores anormales

### Objetivos secundarios
* Desarrollar en C sobre el ARM de la Zybo la adquisición I²C del sensor de saturación y la adquisición del
sensor cardíaco analógico, con filtrado digital y cálculo de frecuencia cardíaca y SpO2.

* Desarrollar controladores para mostrar valores y una gráfica ECG en la pantalla; incorporar patrones de alerta
sonora y vibratoria ante parámetros fuera de límites.

---

## 2. Arquitectura del Sistema

El proyecto aprovecha el enfoque de **codiseño Hardware/Software** del SoC Zynq-7000:
* **Processing System (PS - ARM Cortex-A9):** Ejecuta la aplicación *bare-metal* desarrollada en **Vitis**, encargada de configurar los sensores, leer la FIFO del MAX30102 a 50 Hz, procesar las ventanas de muestreo (~8 s), consultar el MLX90614, actualizar la OLED, controlar el buzzer y transmitir diagnósticos por UART.
* **Programmable Logic (PL - FPGA Artix-7):** Implementa los controladores periféricos (**AXI IIC** y salida digital para el buzzer) conectados al procesador mediante el bus estándar **AXI4-Lite**, enrutando las señales hacia los conectores físicos **PMOD** de la tarjeta.

### Diagrama de Arquitectura General (PS / PL y Periféricos)

```mermaid
flowchart LR
    subgraph ZYNQ["SoC Zynq-7000 (Zybo Z7-10)"]
        subgraph PS["Processing System (PS - ARM Cortex-A9)"]
            CPU["Aplicación Bare-Metal (Vitis)\n• Adquisición 50 Hz\n• Cálculo BPM / SpO2\n• Lectura Temp & Control OLED"]
            UART["UART1\n115200 bps"]
        end

        subgraph PL["Programmable Logic (PL - Vivado Block Design)"]
            AXI["AXI Interconnect / SmartConnect"]
            IIC0["AXI IIC 0\n(MAX30102)"]
            IIC1["AXI IIC 1\n(Pantalla OLED)"]
            IIC2["AXI IIC 2\n(MLX90614 - 100 kHz)"]
            GPIO["AXI GPIO / PWM\n(Control Buzzer)"]
        end
    end

    CPU <-->|M_AXI_GP0| AXI
    AXI <--> IIC0
    AXI <--> IIC1
    AXI <--> IIC2
    AXI <--> GPIO

    IIC0 <-->|I2C| S1["Sensor MAX30102\n(PPG: IR / RED)"]
    IIC1 <-->|I2C| OLED["Pantalla OLED\n(Visualización Local)"]
    IIC2 <-->|SMBus 100 kHz - 0x5A| S2["Sensor MLX90614\n(Temp. Infrarroja)"]
    GPIO -->|Pin T14| BUZ["Buzzer\n(Alerta Sonora)"]
    UART -->|USB-UART| PC["Terminal Serial PC\n(Telemetría / Debug)"]
```

### Flujo de Procesamiento de Datos

```mermaid
flowchart TD
    A["Inicio del Sistema\nInicialización AXI IIC, OLED y Buzzer"] --> B["Lectura continua FIFO MAX30102\n(Frecuencia de muestreo: 50 Hz)"]
    B --> C{"¿Señal IR válida?\n(Dedo presente y estable)"}
    C -- No --> D["Mostrar estado en OLED\nEnviar diagnóstico UART"]
    C -- Sí --> E["Cálculo en ventana (~8 s)\nExtracción de picos, IBI, RMS y AC"]
    E --> F["Estimación de BPM y SpO2"]
    F --> G["Lectura de temperatura\nMLX90614 (AXI IIC 2 - 0x5A)"]
    G --> H{"¿Sensor MLX90614 responde?"}
    H -- Sí --> I["Actualizar OLED con BPM, SpO2 y Temp"]
    H -- No --> J["OLED: 'Sin sensor' / UART: TEMPx10=-9999"]
    I --> K["Evaluar alertas en Buzzer\ny reportar trama completa por UART"]
    J --> K
    K --> B
```

### Mapa de Periféricos e Interfaces Físicas

| Periférico | Protocolo | IP en Vivado | Dirección I2C | Conector / Pines Zybo Z7-10 |
| :--- | :--- | :--- | :--- | :--- |
| **MAX30102** | I2C | `axi_iic_0` *(verificar nombre)* | `0x57` | PMOD `[JE/JC - confirmar pines]` |
| **Pantalla OLED** | I2C | `axi_iic_1` *(verificar nombre)* | `0x3C` | PMOD `[JE/JC - confirmar pines]` |
| **MLX90614** | SMBus / I2C (100 kHz) | `axi_iic_2` | `0x5A` | **PMOD JD**: `U14` (SCL), `U15` (SDA) |
| **Buzzer** | Digital / GPIO | `axi_gpio_0` *(o PWM)* | N/A | **PMOD JD**: `T14` (Pin 1) |
| **Consola Serial** | UART (115200 8N1) | `processing_system7` (UART1) | N/A | USB-UART integrado (PROG/UART) |

---

## 3. Implementación en Hardware (Vivado)

El diseño de hardware se construye mediante **IP Integrator (Block Design)** en Vivado, definiendo la infraestructura física sobre la que correrá el software:

1. **ZYNQ7 Processing System (`processing_system7_0`):**
   * Se configura con el *board preset* oficial de la **Zybo Z7-10** (relojes del sistema, DDR3, UART1 habilitada y puerto maestro `M_AXI_GP0`).
   * Provee el reloj de referencia (`FCLK_CLK0`, típicamente 50 MHz o 100 MHz) y la señal de reset hacia toda la lógica programable (PL).
2. **Controladores de Comunicación (`AXI IIC`):**
   * Se instancian controladores **AXI IIC** independientes para evitar colisiones de bus y desajustes de frecuencia entre periféricos.
   * **Configuración crítica del MLX90614 (`axi_iic_2`):** El sensor opera bajo el estándar **SMBus**, cuya frecuencia máxima es **100 kHz**. El parámetro *IIC Frequency* de `axi_iic_2` se fija estrictamente en `100 kHz`.
3. **Interfaz del Buzzer:**
   * Implementada mediante un bloque **AXI GPIO** (o módulo generador de tono) mapeado en memoria para activación controlada desde el PS.
4. **Interconexión y Mapa de Direcciones:**
   * El bloque **AXI Interconnect** conecta `M_AXI_GP0` con todos los periféricos esclavos en la PL.
   * En el **Address Editor**, cada IP recibe una dirección base única (exportada luego a `xparameters.h`).
5. **Restricciones Físicas (`hardware/constraints/zybo_z7_10.xdc`):**
   * Enruta los puertos externos (`IIC_scl_io`, `IIC_sda_io` y salida del buzzer) a los pines físicos PMOD con estándar eléctrico `LVCMOS33`.
   * Incluye resistencias internas `PULLUP true` en las líneas I2C/SMBus cuando el módulo no integra pull-ups externos adecuados.
6. **Exportación hacia Vitis (`.xsa`):**
   * Tras completar *Synthesis*, *Implementation* y *Generate Bitstream*, Vivado exporta el archivo **XSA** (*Xilinx Support Archive*) incluyendo el bitstream. Este archivo encapsula la descripción del hardware, el mapa de direcciones y el archivo binario de configuración de la FPGA.

*(Colocar aquí la captura del Block Design: `![Block Design Vivado](docs/architecture/vivado_block_design.png)`)*

---

## 4. Implementación en Software (Vitis Unified IDE)

El software se desarrolla en **C (bare-metal / standalone)** sobre **Vitis Unified IDE**, siguiendo la arquitectura de componentes:

1. **Platform Component (Capa de Abstracción de Hardware):**
   * Se genera importando el archivo `.xsa` producido por Vivado.
   * Compila automáticamente el **BSP (Board Support Package)** con las librerías oficiales de Xilinx/AMD (`xiic.h`, `xgpio.h`, `xil_printf.h`, `sleep.h`) y genera `xparameters.h` con las direcciones base de cada IP de la PL.
2. **Application Component (Lógica Principal):**
   * Se enlaza con la plataforma y ejecuta el flujo principal de monitoreo:
     * **Inicialización:** Configura registros del MAX30102 (frecuencia de 50 Hz, corriente de LEDs IR/RED), inicializa la pantalla OLED y prepara los buses I2C.
     * **Adquisición y Procesamiento:** Lee muestras periódicas de la FIFO del MAX30102, evalúa presencia de dedo y estabilidad de la señal (`RMS`, `AC`, detección de picos e intervalos `IBI`) en ventanas de ~8 segundos para calcular **BPM** y **SpO2**.
     * **Lectura Térmica:** Consulta el registro de temperatura del objeto en el MLX90614 (`0x5A`) vía `axi_iic_2`. Si no recibe ACK del bus, reporta `TEMPx10=-9999` por UART e indica `"Sin sensor"` en la pantalla OLED.
     * **Visualización y Telemetría:** Refresca los valores en la OLED, dispara el buzzer según las condiciones configuradas y envía una línea estructurada de diagnóstico por UART.

---

## 5. Requisitos de Hardware y Software

### Hardware
* Tarjeta de desarrollo **Digilent Zybo Z7-10** (SoC Zynq-7000 XC7Z010).
* Sensor óptico de pulso y oximetría **MAX30102**.
* Sensor infrarrojo de temperatura **MLX90614** (versión 3.3V para conexión directa a PMOD, o módulo 5V con conversor de nivel lógico).
* Pantalla **OLED I2C** (controlador SSD1306 / SH1106).
* **Buzzer** piezoeléctrico (activo o pasivo según configuración).
* Cables jumper hembra-macho / protoboard y cable micro-USB para alimentación, JTAG y UART.

### Software
* **AMD Vivado Design Suite** (versión `2025.2` o compatible).
* **AMD Vitis Unified IDE** (versión `2025.2` o compatible).
* Terminal serial compatible con UART a **115200 bps** (integrada en Vitis, PuTTY, Tera Term o Screen).
* Drivers JTAG/UART de Digilent instalados.

---

## 6. Instrucciones de Compilación, Síntesis y Ejecución

### Parte A: Generación de Hardware en Vivado
1. Clonar el repositorio:
   ```bash
   git clone <URL_DEL_REPOSITORIO>
   cd monitor-signos-vitales-zybo
   ```
2. Abrir **Vivado** y reconstruir el proyecto usando el script en `hardware/vivado/scripts/` (o abrir el proyecto `.xpr` si se incluye).
3. Verificar que `hardware/constraints/zybo_z7_10.xdc` esté agregado como archivo de restricciones activo y que `axi_iic_2` esté configurado a **100 kHz**.
4. Ejecutar en orden:
   * **Run Synthesis**
   * **Run Implementation**
   * **Generate Bitstream**
5. Exportar el hardware: `File -> Export -> Export Hardware`, seleccionando **Include bitstream**, y guardar el archivo `.xsa` en `hardware/vivado/xsa/`.

### Parte B: Compilación y Ejecución en Vitis Unified IDE
1. Abrir **Vitis Unified IDE** y seleccionar un workspace limpio.
2. **Crear Platform Component:**
   * `File -> New Component -> Platform`.
   * Seleccionar el archivo `.xsa` exportado en el paso anterior.
   * Seleccionar el dominio `standalone_ps7_cortexa9_0` y compilar (**Build**).
3. **Crear Application Component:**
   * `File -> New Component -> Application`.
   * Asociar la plataforma recién creada.
   * Copiar los archivos fuente desde `software/vitis_app/src/` dentro de la carpeta `src/` de la aplicación y compilar (**Build**).
4. **Conectar y Ejecutar en la Zybo Z7-10:**
   * Conectar los sensores en los PMOD correspondientes y verificar el voltaje de alimentación (3.3 V).
   * Conectar el cable USB al puerto **PROG/UART** y encender la tarjeta (jumper `JP5` en modo **JTAG**).
   * Abrir el monitor serial a **115200 bps** en el puerto COM asignado.
   * En Vitis, ejecutar **Run** sobre el Application Component (esto programa el bitstream en la PL y carga el ejecutable `.elf` en el ARM).

---

## 7. Resultados Obtenidos y Evidencia de Funcionamiento

### Formato de Telemetría por Consola UART (115200 bps)
Al iniciar el sistema y completar ventanas de medición (~8 segundos), la terminal reporta el estado y métricas del algoritmo:

```text
Prueba BPM 50 Hz - MAX30102 + MLX90614 con Buzzer Integrado
BPM=74 SPO2x10=982 TEMPx10=365 RMS_R=520 RB=510 C=0 COR=95 J=8/8 V=4 R1=508 R2=512
```

* `BPM`: Frecuencia cardíaca estimada (latidos por minuto).
* `SPO2x10`: Saturación de oxígeno multiplicada por 10 (ej. `982` = `98.2%`).
* `TEMPx10`: Temperatura en décimas de °C (ej. `365` = `36.5 °C`; `-9999` indica ausencia de respuesta ACK en el bus SMBus).
* `RMS_R`, `COR`, `J`, `V`: Indicadores internos de calidad de señal PPG y correlación entre canales.

### Resumen de Métricas de Validación
*(Completar con las mediciones reales de las pruebas del grupo)*

| Parámetro | Referencia (Instrumento Comercial) | Sistema Zybo Z7-10 | Error Relativo / Observación |
| :--- | :--- | :--- | :--- |
| **Frecuencia Cardíaca (BPM)** | `[ej. 75 BPM]` | `[ej. 74 BPM]` | `[ej. 1.3%]` |
| **Saturación SpO2 (%)** | `[ej. 98%]` | `[ej. 98.2%]` | `[ej. 0.2%]` |
| **Temperatura (°C)** | `[ej. 36.6 °C]` | `[ej. 36.5 °C]` | `[ej. 0.1 °C]` |

### Evidencias Visuales
* **Montaje físico en Zybo Z7-10:** `![Montaje físico](docs/wiring/montaje_zybo.jpg)`
* **Pantalla OLED en operación:** `![Pantalla OLED](docs/results/oled_funcionando.jpg)`
* **Captura de consola UART:** `![Consola UART](docs/results/uart_log.png)`
* **Video demostrativo:** `[Agregar enlace a YouTube/Drive si aplica]`

---

## 8. Integrantes del Grupo

* **[Nombre Integrante 1]** — Diseño en Vivado / Constraints `.xdc`
* **[Nombre Integrante 2]** — Drivers I2C y adquisición de sensores (Vitis)
* **[Nombre Integrante 3]** — Procesamiento de señal, OLED, pruebas y documentación
