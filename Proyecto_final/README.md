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

## 2. Descripción del Problema y Objetivos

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

## 2. Hardware a implementar

### Hardware
* Tarjeta de desarrollo **Digilent Zybo Z7-10** (SoC Zynq-7000 XC7Z010).
* Sensor óptico de pulso y oximetría **MAX30102**.
* Sensor infrarrojo de temperatura **MLX90614** (Se emplea una entrada de 3.3 V).
* Pantalla **OLED I2C** (controlador SSD1306 ).
* **Buzzer** activo I/O.
* Cables jumper hembra-macho / protoboard y cable micro-USB para alimentación de la tarjeta.
  
## 3. Arquitectura del Sistema

* **Processing System (PS - ARM Cortex-A9):** En este caso ejecuta el programa desarrollado en lenguaje C (main.c) realizado en vitis. En el cual se encuentra todo lo necesario para realizar las lecturas realizadas por los sensores implementados. Implementar los respectivos filtros digitales para obtener los valores encesarios para calcular la frecuencia cardiaca (BPM) y saturación de oxigeno SpO2.
 Actualizar en tiempo real la pantalla OLED 0.96, etc.
* **Programmable Logic (PL - FPGA Artix-7):** Se implementan los controladores dedicados a cada uno de los periféricos (Los **AXI IIC** para el sensor  de saturación de oxigeno, de temperatura y la pantalla OLED 0.96 y **AXI GPIO** para el buzzer activo, los cuales van conectados al bus estandar de la placa de desarrollo). Al final lo que se termina haciendo es enrutar todas las señales hacia los pines físicos de los conectores PMOD.



### Diagrama de Arquitectura General (PS / PL y Periféricos)

```mermaid
flowchart LR

subgraph ZYNQ["SoC Zynq-7000 (Zybo Z7-10)"]

subgraph PS["Processing System (PS - ARM Cortex-A9)"]

CPU["Aplicación (Vitis)\n• Cálculo BPM / SpO2\n• Lectura Temp & Control OLED"]

end



subgraph PL["Programmable Logic (PL - Vivado Block Design)"]

AXI["AXI Interconnect / SmartConnect"]

IIC_0["AXI IIC 0\n(MAX30102)"]

IIC_1["AXI IIC 1\n(Pantalla OLED)"]

IIC_2["AXI IIC 2\n(MLX90614 - 100 kHz)"]

GPIO["AXI GPIO \n(Control Buzzer activo)"]

end

end



CPU <-->|M_AXI_GP0| AXI

AXI <--> IIC_0

AXI <--> IIC_1

AXI <--> IIC_2

AXI <--> GPIO



IIC_0 <-->|I2C| S1["Sensor MAX30102\n( Adquisición fotopletismográfica: IR / RED)"]

IIC_1 <-->|I2C| OLED["Pantalla OLED\n(Visualización Local)"]

IIC_2 <-->|I2C 100 kHz | S2["Sensor MLX90614\n(Adquisición temperatura: sensor Infrarrojo)"]

GPIO -->|I/O| BUZ["Buzzer\n(Alerta Sonora)"]

```


### Mapa de Periféricos e Interfaces Físicas

| Periférico | Protocolo | IP en Vivado | Dirección I2C | Conector / Pines Zybo Z7-10 |
| :--- | :--- | :--- | :--- | :--- |
| **MAX30102** | I2C | `axi_iic_0` | `0x57` | **PMOD JC**: `V15` (SCL), `W15` (SDA) |
| **Pantalla OLED SSD1306** | I2C | `axi_iic_1` | `0x3C` | **PMOD JC**: `W14` (SCL), `Y14` (SDA) |
| **MLX90614** | I2C (100 kHz) | `axi_iic_2` | `0x5A` | **PMOD JD**: `U14` (SCL), `U15` (SDA) |
| **Buzzer** |  GPIO | `axi_gpio_0` *(o PWM)* | N/A | **PMOD JD**: `T14` (Pin 1) |


---

## 3. Implementación en Hardware (Vivado)

El diseño de hardware se construyo mediante el **IP Integrator (Block Design)** en Vivado, definiendo la infraestructura física sobre la que correrá el software:

1. **ZYNQ7 Processing System (`processing_system7_0`):**
   * Se configura con el *board preset* oficial de la **Zybo Z7-10** (Basicamente, configura tdos los parametros itnernos del procesador, como lo son los relojes del sistema, la memoria DDR3, el puerto maestro `M_AXI_GP0`, etc.).
   * Provee el reloj de referencia (`FCLK_CLK0`, generalmente de una frecuencia alta) y la señal de reset hacia toda la lógica programable (PL).
   * Dentro del bloque se encuentran el procesador, el cual ejecuta de forma secuencial el firmware compilado en vitis.
2. **Controladores de Comunicación (`AXI IIC`):**
   * Estos son controladores de Hardware sintetizados dentro de la logica programable de la FPGA, los cuales actuan practicamente como puetes entre el bus interno del procesador y el protocolo fisico I2C (El cual maneja dos lineas bidireccionales **SCL y SDA**).
   * Por un lado se tienen las entradas para el reloj y el reset, las cuales sincronizan los registros internos del controlador y sirve como base de tiempo para dividir la frecuencia y generar el reloj SCL hacia los dispositivos externos y por otro el reset emite una señal de reinicio sincrono para limpiar registros en el momento en el que el procesador se reinicia.
   * **S_AXI** se encarga de recibir las ordenes de lectura y escritura enviadas desde el código C en vitis.
   *  Se instancian controladores **AXI IIC** y estos son independientes para evitar colisiones de bus y desajustes de frecuencia entre periféricos .
   * **Configuración crítica del MLX90614 (`axi_iic_2`):** El sensor opera bajo el estándar **SMBus**, cuya frecuencia máxima es **100 kHz**. Por lo tanto el parámetro *IIC En el caso de la frecuencia de `axi_iic_2`, esta se fija estrictamente en `100 kHz`.
   * 
4. **Interfaz del Buzzer:**
   * Implementada mediante un bloque **AXI GPIO** (o módulo generador de tono) mapeado en memoria para activación controlada desde el PS.
5. **Interconexión y Mapa de Direcciones:**
   * El bloque **AXI Interconnect** conecta `M_AXI_GP0` con todos los periféricos esclavos en la PL.
   * En el **Address Editor**, cada IP recibe una dirección base única (exportada luego a `xparameters.h`).
6. **Restricciones Físicas (`hardware/constraints/zybo_z7_10.xdc`):**
   * Enruta los puertos externos (`IIC_scl_io`, `IIC_sda_io` y salida del buzzer) a los pines físicos PMOD con estándar eléctrico `LVCMOS33`.
   * Incluye resistencias internas `PULLUP true` en las líneas I2C/SMBus cuando el módulo no integra pull-ups externos adecuados.
7. **Exportación hacia Vitis (`.xsa`):**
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

## 5. Diseño 3D


---

## 6. .........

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
* **Montaje físico en Zybo Z7-10:** 
* **Pantalla OLED en operación:** 
* **Captura de consola UART:** 
* **Video demostrativo:** 

---
