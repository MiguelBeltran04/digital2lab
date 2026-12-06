# Prototipo Médico de Evaluación de Cardio y Oxigenación (PROMECO)

## 1. Integrantes del grupo

* Miguel Esteban Beltran Silva
* Sebastian Camilo Ortegon Hernandez
* Andres Jacobo Rojas Gonzales

## 2. Resumen del proyecto

PROMECO es un prototipo académico para monitorear signos vitales desarrollado sobre la tarjeta **Digilent Zybo Z7-10**. El sistema permite medir:

* **Frecuencia cardíaca (BPM) y saturación de oxígeno estimada (SpO2):** se obtienen procesando la señal óptica de fotopletismografía (PPG) del sensor MAX30102.
* **Temperatura superficial:** se mide sin contacto mediante el sensor infrarrojo MLX90614.

Los valores calculados se muestran en una pantalla OLED de 128x64 píxeles, se envían por consola serial (UART) y se acompañan de alertas sonoras con un buzzer. El equipo actualiza los resultados aproximadamente cada 8 segundos.

**Nota sobre el alcance:** este prototipo tiene fines exclusivamente académicos y sus mediciones no están validadas clínicamente. El valor de SpO2 es referencial, ya que se calcula a partir de una ecuación empírica general sin calibración médica, y la temperatura registrada corresponde únicamente a la superficie de la piel, no a la temperatura corporal interna.

## 3. Descripción del problema y objetivos

### Problemática

Fuera de un entorno hospitalario no siempre se cuenta con equipos accesibles para revisar signos cardiorrespiratorios básicos. Poder hacer un seguimiento sencillo de la frecuencia cardíaca y la saturación de oxígeno ayuda a tener una primera observación preventiva, especialmente en lugares con recursos limitados.

### Objetivo principal

Diseñar e implementar sobre la tarjeta Zybo Z7-10 un sistema de monitoreo de signos vitales capaz de adquirir señales de fotopletismografía y temperatura superficial, procesarlas para estimar los BPM y la SpO2, y presentar los resultados en pantalla junto con alertas sonoras.

### Objetivos específicos

* Programar en C, sobre el procesador ARM de la Zybo, la lectura por I2C de los sensores MAX30102 y MLX90614.
* Implementar el filtrado digital de la señal PPG y los algoritmos para estimar frecuencia cardíaca y SpO2, incluyendo filtros de calidad para descartar lecturas con ruido o movimiento.
* Desarrollar el controlador de la pantalla OLED y una interfaz tipo monitor donde se visualicen los datos y mensajes de estado.
* Integrar avisos sonoros que alerten cuando no hay dedo en el sensor y que indiquen el rango del pulso medido.

## 4. Hardware utilizado

| Componente | Descripción | Función en el proyecto |
| :--- | :--- | :--- |
| **Digilent Zybo Z7-10** | Tarjeta basada en el SoC Zynq-7000 XC7Z010 (procesador ARM Cortex-A9 dual-core + FPGA). | Ejecuta el programa principal, aloja los controladores de periféricos y alimenta los módulos a 3.3 V por los puertos PMOD. |
| **MAX30102** | Sensor oxímetro de pulso con LED rojo, LED infrarrojo, fotodetector y memoria FIFO de 32 muestras. | Captura la señal PPG roja e infrarroja para calcular BPM y SpO2. |
| **MLX90614** | Termómetro infrarrojo sin contacto con interfaz SMBus (hasta 100 kHz). | Mide la temperatura superficial de la piel. |
| **Pantalla OLED 0.96"** | Pantalla monocromática de 128x64 píxeles con controlador SSD1306 e interfaz I2C. | Muestra las lecturas, estados del sistema y códigos de error. |
| **Buzzer activo** | Zumbador con oscilador interno que se activa con un nivel lógico alto. | Genera los avisos sonoros. |
| **Cables jumper** | Cables Dupont de interconexión. | Conectan los módulos a los pines PMOD de la tarjeta. |

Como todos los módulos integran sus propios reguladores y resistencias *pull-up* en las líneas I2C, no hizo falta añadir componentes externos.

## 5. Arquitectura del sistema

El diseño aprovecha las dos partes del SoC Zynq-7000 repartiendo las tareas de la siguiente manera:

* **Processing System (PS - ARM Cortex-A9):** corre el código en C (`main.c`) creado en Vitis. Se encarga de toda la lógica: lee los sensores, filtra las señales, calcula BPM y SpO2, dibuja la interfaz en la OLED, controla el buzzer y manda la telemetría por UART.
* **Programmable Logic (PL - FPGA):** implementa únicamente los bloques de hardware para comunicarse con los periféricos, compuestos por tres controladores **AXI IIC** (uno para cada dispositivo I2C) y un **AXI GPIO** para el buzzer. En la FPGA no se hace procesamiento digital de señales; solo adapta los buses hacia los pines PMOD.

El procesador se comunica con la lógica programable mediante el puerto **M_AXI_GP0** y el bus **AXI**. Cada periférico tiene asignado un espacio en memoria que el código consulta y escribe por sondeo (*polling*), sin usar interrupciones.

Por otro lado, el PS utiliza la memoria **DDR3** para el programa y los datos, la **UART1** (configurada a 115200 baudios por el puerto USB) para la consola y genera tanto el **reloj de 50 MHz** (`FCLK_CLK0`) como la señal de reset para la FPGA.

### Diagrama de arquitectura

```mermaid
flowchart LR

subgraph ZYNQ["SoC Zynq-7000 (Zybo Z7-10)"]

  subgraph PS["Processing System (ARM Cortex-A9)"]
    CPU["Aplicacion en Vitis<br/>- Filtrado y calculo de BPM / SpO2<br/>- Lectura de temperatura<br/>- Pantalla y buzzer"]
    UART["UART1<br/>115200 baudios"]
  end

  subgraph PL["Programmable Logic (Block Design en Vivado)"]
    AXI["AXI Interconnect"]
    IIC_0["AXI IIC 0"]
    IIC_1["AXI IIC 1"]
    IIC_2["AXI IIC 2"]
    GPIO["AXI GPIO<br/>(1 bit de salida)"]
  end

end

CPU <-->|M_AXI_GP0| AXI
CPU --> UART
AXI <--> IIC_0
AXI <--> IIC_1
AXI <--> IIC_2
AXI <--> GPIO

IIC_0 <-->|I2C 100 kHz| S1["MAX30102<br/>(PPG rojo / infrarrojo)"]
IIC_1 <-->|I2C 100 kHz| OLED["Pantalla OLED SSD1306"]
IIC_2 <-->|SMBus 100 kHz| S2["MLX90614<br/>(temperatura infrarroja)"]
GPIO -->|Salida digital| BUZ["Buzzer activo"]
UART -->|USB| PC["PC<br/>(terminal serial)"]
```

### Mapa de periféricos e interfaces físicas

| Periférico | Protocolo | IP en Vivado | Dirección I2C | Dirección base AXI | Pines Zybo Z7-10 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **MAX30102** | I2C | `axi_iic_0` | `0x57` | `0x4160_0000` | **JC1** `V15` (SCL), **JC2** `W15` (SDA) |
| **OLED SSD1306** | I2C | `axi_iic_1` | `0x3C` | `0x4161_0000` | **JC7** `W14` (SCL), **JC8** `Y14` (SDA) |
| **MLX90614** | SMBus (I2C) | `axi_iic_2` | `0x5A` | `0x4162_0000` | **JD7** `U14` (SCL), **JD8** `U15` (SDA) |
| **Buzzer** | GPIO | `axi_gpio_0` | N/A | `0x4120_0000` | **JD1** `T14` |

### Uso de tres controladores I2C independientes

Aunque los tres dispositivos tienen direcciones distintas y podrían conectarse a un mismo bus, decidimos instanciar un controlador por separado por tres razones prácticas:

1. **Aislamiento de fallos:** si un sensor se suelta o deja bloqueada la línea SDA/SCL, los demás siguen operando (por ejemplo, la pantalla puede avisar si falló el MAX30102).
2. **Depuración más sencilla:** permite probar cada módulo individualmente sin interferencias.
3. **Independencia de frecuencias:** el MLX90614 soporta máximo 100 kHz por SMBus; tener buses separados permite subir la velocidad de la pantalla en el futuro sin afectar al termómetro. Por ahora, los tres trabajan a 100 kHz.

## 6. Implementación en hardware (Vivado)

El hardware se armó utilizando el **IP Integrator (Block Design)** en **Vivado 2025.2** con los siguientes bloques:

1. **ZYNQ7 Processing System (`processing_system7_0`):** se cargó el *board preset* de la Zybo Z7-10 para dejar configurados los relojes, la memoria DDR3, la UART y el puerto `M_AXI_GP0`. El procesador corre a 666.67 MHz y entrega a la PL el reloj `FCLK_CLK0` de **50 MHz** junto con el reset.
2. **Controladores I2C (`axi_iic_0`, `axi_iic_1`, `axi_iic_2`):** sirven de interfaz entre el bus AXI y las líneas bidireccionales de drenador abierto **SCL** y **SDA**. Dividen el reloj de 50 MHz para generar la señal de 100 kHz compatible tanto con los dispositivos I2C como con el estándar SMBus del MLX90614.
3. **Controlador del buzzer (`axi_gpio_0`):** bloque **AXI GPIO** configurado a **1 bit** solo de salida, que traduce las escrituras del procesador en niveles de 0 V o 3.3 V en el pin del buzzer.
4. **Interconexión y reset (`axi_interconnect_0`, `proc_sys_reset_0`):** conectan el puerto `M_AXI_GP0` con los cuatro bloques periféricos y sincronizan el reset con el reloj de 50 MHz. En el **Address Editor** se asignaron las direcciones base que luego Vitis importa en `xparameters.h`.
5. **Restricciones físicas (`Archivos/constraints.xdc`):** mapean las señales externas (`IIC_0`, `iic_oled`, `iic_temp` y `buzzer_out`) a los pines físicos de los puertos PMOD bajo el estándar `LVCMOS33` (3.3 V).

<!-- Captura del Block Design: ![Block Design](docs/block_design.png) -->

## 7. Implementación en software (Vitis Unified IDE)

El código se escribió en **C bare-metal (standalone)**, sin sistema operativo, usando **Vitis Unified IDE 2025.2**. El proyecto se divide en dos partes:

* **Platform Component:** creado a partir del archivo `.xsa` exportado desde Vivado. Genera el **BSP (Board Support Package)** con las librerías de AMD/Xilinx (`xiic.h`, `xgpio.h`, `xil_printf.h`, `sleep.h`) y el encabezado `xparameters.h` con el mapa de direcciones.
* **Application Component:** contiene el código fuente en `main.c`, que se compila contra la plataforma y corre directamente sobre el ARM Cortex-A9.

## 8. Funcionamiento del código

Toda la lógica del programa está centralizada en `main.c` y organizada en los siguientes módulos:

| Bloque | Función |
| :--- | :--- |
| Configuración | Direcciones base de `xparameters.h`, registros internos de los sensores y constantes de medición. |
| Buzzer | Control de encendido fijo y secuencia de pitidos mediante una máquina de estados que avanza mientras se esperan muestras, evitando bloquear la adquisición. |
| Fuente 5x7 | Arreglo con el mapa de bits de caracteres (números, mayúsculas, símbolos y espacio) para renderizar texto en la OLED. |
| Driver OLED | Inicialización del controlador SSD1306 y rutinas para escribir texto normal, centrado y a doble escala. |
| MLX90614 | Lectura del registro de temperatura del objeto y conversión a grados Celsius. |
| MAX30102 | Configuración de registros, limpieza de la FIFO antes de medir y lectura de las muestras roja e infrarroja. |
| Procesamiento | Filtrado digital de la señal PPG y cálculo de BPM y SpO2. |
| Interfaz | Dibujo de la pantalla principal tipo monitor y pantallas de alertas/errores. |
| `main()` | Rutina de arranque y bucle principal de medición. |

### Inicialización

Al encender la tarjeta, el sistema activa el buzzer de forma continua, inicializa la pantalla OLED, envía un mensaje de arranque por UART y verifica la comunicación con el MAX30102 leyendo su registro de identificación (`0x15`). Si el sensor no contesta, muestra un aviso en pantalla y reintenta cada segundo hasta detectarlo.

### Ciclo de medición

Una vez listo el hardware, el programa entra en un bucle infinito con estos pasos:

1. **Preparar el sensor:** apaga el MAX30102, limpia su memoria FIFO, verifica que haya quedado vacía y lo enciende en modo SpO2.
2. **Adquirir muestras:** captura 400 muestras de los canales rojo e infrarrojo a 50 Hz (8 segundos en total), consultando la FIFO cada 3 ms hasta que haya un dato disponible.
3. **Filtrar:** pasa las señales por un filtro pasa-altos de 0.4 Hz y un pasa-bajos de 5 Hz para aislar la onda de pulso, eliminando el nivel DC, variaciones lentas por respiración y ruido de alta frecuencia. También guarda el promedio DC de cada canal.
4. **Verificar presencia del dedo:** si el promedio infrarrojo cae por debajo de 15 000 o supera 245 000, asume que no hay dedo puesto, lo avisa en pantalla y reinicia el ciclo.
5. **Leer temperatura:** consulta el valor actual del sensor MLX90614.
6. **Calcular BPM:** si la señal tiene mucho ruido o artefactos y no da un resultado confiable, muestra el aviso de señal inestable y vuelve al paso 1.
7. **Calcular SpO2 y mostrar resultados:** estima la saturación, refresca la pantalla OLED, dispara la secuencia del buzzer y envía la trama de datos por UART.

### Cálculo de la frecuencia cardíaca

1. Se ignoran las primeras 30 muestras (0.6 s) mientras se estabiliza la respuesta transitoria de los filtros.
2. Se verifica que la amplitud de la señal sea suficiente para analizarla.
3. Se define un umbral dinámico ajustado a la amplitud de la señal del usuario.
4. Se detectan los picos que cruzan ese umbral evaluando tanto la señal normal como la invertida, ya que el desfase del filtro puede hacer que el latido se vea como máximo o como mínimo.
5. Se miden los intervalos entre picos consecutivos y se conservan solo los que caen dentro del rango fisiológico de 40 a 167 BPM.
6. Se filtran los intervalos atípicos que se desvíen más de un 20 % respecto a la mediana.
7. Se obtiene el pulso con `BPM = 60 * 50 / intervalo_promedio` y se suaviza frente a la lectura anterior ponderando 55 % el dato nuevo y 45 % el previo.

### Cálculo de la SpO2

La estimación se basa en la diferencia de absorción óptica entre la hemoglobina oxigenada (absorbe más luz infrarroja) y la desoxigenada (absorbe más luz roja). Para cada latido detectado se calcula el cociente:

```text
R = (AC_rojo / DC_rojo) / (AC_IR / DC_IR)
```

donde AC representa la amplitud pico a pico del latido y DC el nivel continuo de la señal. Luego se toma la mediana de R y se aplica la relación empírica:

```text
SpO2 = 110 - 25 * R
```

Antes de dar por válido el dato, el código exige que exista buena correlación entre las señales roja e infrarroja, que se hayan detectado al menos 5 latidos consistentes y que el valor de R no cambie bruscamente entre la primera y la segunda mitad de los 8 segundos. Si falla alguno de estos criterios, se descarta el cálculo de SpO2 de esa ventana.

## 9. Comportamiento del prototipo

### Tiempos de respuesta

El sistema trabaja por bloques independientes de **8 segundos**: configura el sensor, toma las 400 muestras, lo apaga, procesa los datos y actualiza la pantalla. Como no se solapan muestras entre ventanas, aparece una medición nueva cada 8 segundos aproximadamente; al poner el dedo por primera vez, el primer dato válido puede tardar hasta unos 16 segundos si coincide con una ventana ya iniciada.

### Estados posibles del sistema

| Situación | Pantalla | Buzzer | Consola UART |
| :--- | :--- | :--- | :--- |
| Encendido | `INICIALIZANDO / SENSOR MAX30102` | Continuo | Mensaje de inicio |
| Sensor de pulso ausente al encender | `ERROR I2C / ID` (reintenta cada segundo) | Continuo | N/A |
| Sensor listo | `COLOQUE EL DEDO / ESPERE 8 SEG.` | Continuo | N/A |
| Sin dedo | `COLOQUE EL DEDO / EN EL SENSOR` | Continuo | N/A |
| Señal inestable | `SENAL INESTABLE / MANTENGA EL DEDO QUIETO` y temperatura | Silencio | `BPM invalid reason=...` |
| Movimiento | `REVISE EL DEDO / MANTENGA EL DEDO QUIETO` y temperatura | Silencio | `BPM invalid reason=6` |
| Medición válida | Panel con pulso, SpO2, temperatura y estado | Patrón de pitidos | Línea de resultados |
| Error de lectura del sensor | `ERROR LECTURA` y código E11-E18 | Sin cambios | `MAX30102: error=...` (solo E11-E16) |

### Indicadores en el panel principal

Cuando una ventana termina correctamente, la pantalla muestra el pulso (BPM), la SpO2 estimada, la temperatura y una etiqueta de estado:

| Estado | Significado |
| :--- | :--- |
| `PPG OK` | Medición completa y válida en todos los parámetros. |
| `ANTERIOR` | La SpO2 actual no pasó los filtros de calidad; se retiene el último valor válido (`SPO2 ANT`) hasta por dos ventanas seguidas. |
| `SIN SPO2` | No hay una lectura reciente confiable de SpO2; en pantalla aparece `--.-`. |
| `REVISAR` | El pulso y la SpO2 son válidos, pero falló la lectura del sensor de temperatura (`--.-`). |

### Avisos sonoros

* **Pitido continuo:** suena desde que enciende la tarjeta y mientras no se detecte el dedo en el sensor.
* **Secuencia tras medición válida:** emite un tono largo de 0.5 s seguido de una cantidad de pitidos cortos según la frecuencia cardíaca:

| BPM | Pitidos cortos |
| :--- | :--- |
| 70 - 80 | 1 |
| 60 - 69 u 81 - 90 | 2 |
| Menos de 60 | 2 |
| 91 - 110 | 3 |
| Más de 110 | 4 |

### Códigos de error del sensor de pulso

| Código | Descripción |
| :--- | :--- |
| `E11` / `E12` | Fallo al enviar (TX) o recibir (RX) al consultar el estado de la FIFO |
| `E13` / `E14` | Fallo al enviar (TX) o recibir (RX) al leer los bytes de una muestra |
| `E15` | Desbordamiento de la FIFO (se perdieron muestras) |
| `E16` | Tiempo de espera agotado: no llegaron muestras nuevas en ~360 ms |
| `E17` | La FIFO no quedó vacía después de ejecutar el reinicio |
| `E18` | El sensor no respondió al cambio de modo de operación |

Estos códigos permiten ubicar exactamente en qué punto de la transacción I2C ocurrió el fallo (por ejemplo, diferenciando entre escritura y lectura en E11-E14). En pantalla también se imprime el número de muestra (0 a 399) donde se detuvo y el estado de los punteros de la FIFO antes de reiniciar el sensor y reintentar.

## 10. Evidencia de funcionamiento

**Video demostrativo:** *(agregar enlace)*

## 11. Limitaciones

* El sistema es un prototipo de laboratorio; sus lecturas no tienen validez clínica y la SpO2 no está calibrada contra un oxímetro patrón.
* El sensor infrarrojo mide temperatura superficial de la piel, por lo que no refleja la temperatura corporal central.
* La actualización de datos ocurre por bloques cada 8 segundos y no de forma continua latido a latido.
* Las alertas del buzzer solo indican rangos de frecuencia cardíaca; no existen alarmas sonoras por hipoxia o fiebre.
* No hay almacenamiento en memoria no volátil (SD o Flash); los datos solo se visualizan en tiempo real en la OLED y por UART.
