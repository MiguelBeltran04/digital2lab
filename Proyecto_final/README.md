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

**Nota sobre el alcance:** este prototipo tiene fines exclusivamente académicos y sus mediciones no están validadas clínicamente. El valor de SpO2 es referencial, ya que se calcula a partir de una ecuación empírica general, y la temperatura registrada corresponde únicamente a la superficie de la piel, no a la temperatura corporal interna.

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

### Diagrama de bloques en Vivado

*<img width="1121" height="490" alt="image" src="https://github.com/user-attachments/assets/5b4027d2-a476-4482-99ed-f5f00ea4a8a7" />*

<!-- ![Block Design en Vivado](docs/block_design.png) -->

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

Al encender la tarjeta, el sistema activa el buzzer de forma continua, inicializa la pantalla OLED, envía un mensaje de arranque por UART y verifica la comunicación con el MAX30102 comprobando que su registro de identificación devuelva `0x15`. Si el sensor no contesta, muestra un aviso en pantalla y reintenta cada segundo hasta detectarlo.

### Ciclo de medición

Una vez listo el hardware, el programa entra en un bucle infinito con estos pasos:

1. **Preparar el sensor:** apaga el MAX30102, limpia su memoria FIFO, verifica que haya quedado vacía y lo enciende en modo SpO2.
2. **Adquirir muestras:** captura 400 muestras de los canales rojo e infrarrojo a 50 Hz (8 segundos en total), consultando la FIFO cada 3 ms hasta que haya un dato disponible.
3. **Filtrar:** pasa las señales por un filtro pasa-altos de 0.4 Hz y un pasa-bajos de 5 Hz para aislar la onda de pulso, eliminando el nivel DC, variaciones lentas por respiración y ruido de alta frecuencia. También guarda el promedio DC de cada canal.
4. **Verificar presencia del dedo:** si el promedio infrarrojo cae por debajo de 15 000 o supera 245 000, asume que no hay dedo puesto, lo avisa en pantalla y reinicia el ciclo.
5. **Leer temperatura:** consulta el valor actual del sensor MLX90614.
6. **Calcular BPM:** si la señal tiene mucho ruido o artefactos y no da un resultado confiable, muestra el aviso de señal inestable y vuelve al paso 1.
7. **Calcular SpO2 y mostrar resultados:** dispara la secuencia del buzzer, estima la saturación, refresca la pantalla OLED y envía la trama de datos por UART.

### Diagrama de flujo del programa

```mermaid
flowchart TD
    A(["Inicio"]) --> B["Activar buzzer continuo<br/>Inicializar pantalla OLED<br/>Enviar mensaje de inicio por UART"]
    B --> C{"¿El MAX30102 responde<br/>con su ID 0x15?"}
    C -- No --> C1["Mostrar ERROR I2C / ID<br/>Esperar 1 s"]
    C1 --> C
    C -- Sí --> D["Configurar MAX30102<br/>Mostrar COLOQUE EL DEDO"]
    D --> E["Preparar el sensor<br/>Vaciar y verificar la FIFO"]
    E --> E1{"¿Preparación<br/>correcta?"}
    E1 -- No --> X1["Mostrar ERROR LECTURA E17/E18<br/>Esperar 3 s y reiniciar el sensor"]
    X1 --> E
    E1 -- Sí --> F["Adquirir 400 muestras<br/>roja e infrarroja (8 s a 50 Hz)"]
    F --> F1{"¿Lectura<br/>correcta?"}
    F1 -- No --> X2["Mostrar ERROR LECTURA E11-E16<br/>Esperar 2.5 s y reiniciar el sensor"]
    X2 --> E
    F1 -- Sí --> G["Apagar el sensor<br/>Filtrar las señales<br/>Calcular nivel DC"]
    G --> H{"¿Hay dedo?<br/>IR entre 15 000 y 245 000"}
    H -- No --> H1["Mostrar COLOQUE EL DEDO<br/>Buzzer continuo"]
    H1 --> E
    H -- Sí --> I["Apagar el buzzer continuo<br/>Leer temperatura (MLX90614)"]
    I --> J{"¿BPM válido?"}
    J -- No --> J1["Mostrar SENAL INESTABLE<br/>o REVISE EL DEDO"]
    J1 --> E
    J -- Sí --> K["Suavizar BPM<br/>Iniciar patrón de pitidos"]
    K --> L["Calcular SpO2<br/>(o retener el último valor válido)"]
    L --> M["Actualizar panel OLED<br/>Enviar línea de resultados por UART"]
    M --> E
```

### Cálculo de la frecuencia cardíaca

1. Se ignoran las primeras 30 muestras (0.6 s) mientras se estabiliza la respuesta transitoria de los filtros.
2. Se verifica que la amplitud de la señal sea suficiente para analizarla.
3. Se define un umbral dinámico ajustado a la amplitud de la señal del usuario.
4. Se detectan los picos que cruzan ese umbral evaluando tanto la señal normal como la invertida, y se conserva la polaridad que da resultados más consistentes.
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

### Diagrama de flujo del comportamiento

El siguiente diagrama resume lo que observa el usuario en cada situación: el mensaje en pantalla y la respuesta del buzzer.

```mermaid
flowchart TD
    A(["Encender la tarjeta"]) --> B["Pantalla: INICIALIZANDO<br/>Buzzer: continuo"]
    B --> C{"¿Sensor de pulso<br/>conectado?"}
    C -- No --> C1["Pantalla: ERROR I2C / ID<br/>Buzzer: continuo<br/>Reintenta cada segundo"]
    C1 --> C
    C -- Sí --> D["Pantalla: COLOQUE EL DEDO / ESPERE 8 SEG.<br/>Buzzer: continuo"]
    D --> E["Medición de 8 segundos"]
    E --> F{"¿Falló la lectura<br/>del sensor?"}
    F -- Sí --> F1["Pantalla: ERROR LECTURA + código<br/>Buzzer: sin cambios<br/>Espera y reinicia el sensor"]
    F1 --> E
    F -- No --> G{"¿Hay dedo<br/>en el sensor?"}
    G -- No --> G1["Pantalla: COLOQUE EL DEDO / EN EL SENSOR<br/>Buzzer: continuo"]
    G1 --> E
    G -- Sí --> H{"¿Señal estable?"}
    H -- "No (movimiento)" --> H1["Pantalla: REVISE EL DEDO<br/>Buzzer: silencio"]
    H -- "No (ruido)" --> H2["Pantalla: SENAL INESTABLE<br/>Buzzer: silencio"]
    H1 --> E
    H2 --> E
    H -- Sí --> I["Pantalla: panel con BPM, SpO2 y temperatura<br/>Buzzer: pitido largo + 1 a 4 cortos según el BPM"]
    I --> J{"Estado de SpO2<br/>y temperatura"}
    J -- "Todo válido" --> J1["ESTADO: PPG OK"]
    J -- "SpO2 falló, hay valor reciente" --> J2["SPO2 ANT / ESTADO: ANTERIOR"]
    J -- "SpO2 falló, sin valor reciente" --> J3["SpO2 --.- / ESTADO: SIN SPO2"]
    J -- "Falló la temperatura" --> J4["Temperatura --.- / ESTADO: REVISAR"]
    J1 --> E
    J2 --> E
    J3 --> E
    J4 --> E
```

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

## 10. Resultados

### Frecuencia cardíaca y SpO2

El medidor de frecuencia cardíaca y de saturación de oxígeno funcionó correctamente durante las pruebas:

* **Frecuencia cardíaca:** se comparó con un reloj inteligente que mide BPM. Las lecturas del prototipo coincidieron con las del reloj con una diferencia aproximada de **±4 BPM**, estimada de forma visual durante la comparación. Esta comparación se muestra en uno de los videos de demostración.
* **Saturación de oxígeno:** las lecturas se mantuvieron entre **95 % y 100 %**, el rango esperado para una persona sana en reposo.
* **Estabilización:** el resultado se estabiliza después de **2 o 3 ventanas de medición** (entre 16 y 24 segundos aproximadamente). Esto es coherente con el diseño del programa, que suaviza el BPM con la medición anterior y exige varias pruebas de calidad antes de entregar un valor de SpO2.

### Temperatura

El sensor MLX90614 funciona y permite detectar valores extremos, pero sus lecturas no son extremadamente precisas. Al igual que con el sensor de pulso, es necesario permanecer quieto y tranquilo para obtener valores coherentes.

### Condiciones de medición

Las pruebas mostraron que la calidad de las mediciones depende de que la persona permanezca **quieta durante 2 o 3 ventanas**, sin hablar, reír ni mover la mano. Cuando hay movimiento, el sistema entrega valores erráticos o, en el peor de los casos, no logra calcular las mediciones y muestra el mensaje de señal inestable.

### Evidencia de funcionamiento y resultado final

* **Video 1 — demostración del prototipo:** *(https://drive.google.com/file/d/1-GbGawba4lGBLvWxQZaPWnO3na-DR83q/view)*
* **Video 2 — comparación con reloj inteligente:** *(https://drive.google.com/file/d/17dqKQWxWAeLv5A_SllcWBMZfDhAko8ZN/view)*
* **Imagen 1 — resultado final**  <img width="960" height="1280" alt="image" src="https://github.com/user-attachments/assets/85d8d0f4-58f7-4122-832e-60ae7ad00ab7" />
* **Imagen 2 — resultado final**  <img width="1280" height="960" alt="image" src="https://github.com/user-attachments/assets/bee7f205-2e3f-4163-9d56-cb41548d84f8" />

## 11. Inconvenientes en el desarrollo de los objetivos

El mayor inconveniente del proyecto fue convertir los datos que entregan los sensores en valores coherentes de frecuencia cardíaca, saturación de oxígeno y temperatura:

* **Interpretación de la señal PPG:** el MAX30102 no entrega directamente el pulso ni la SpO2, sino valores de intensidad de luz roja e infrarroja. Para pasar de esas muestras a BPM y SpO2 tuvimos que entender la forma de la onda de pulso y construir todo el procesamiento en el código.
* **Filtrado de la señal:** fue la parte más difícil. La señal llega con un nivel DC muy alto, variaciones lentas por la respiración y ruido por movimiento, lo que generaba picos falsos y resultados incoherentes. El algoritmo pasó por varias versiones hasta llegar a la combinación actual: filtros pasa-altos de 0.4 Hz y pasa-bajos de 5 Hz, umbral dinámico y descarte de intervalos atípicos (sección 8).
* **Estimación de la SpO2:** como depende de la relación entre las amplitudes de los dos canales, el ruido en cualquiera de ellos alteraba el valor de R y producía saturaciones poco confiables. Por eso fue necesario exigir correlación entre canales y coherencia de R dentro de la ventana antes de aceptar el dato.
* **Temperatura:** el MLX90614 entrega un valor crudo que hay que convertir a grados Celsius (`T = raw * 0.02 - 273.15`) y validar contra las banderas de error del sensor. Aun así, las lecturas no son extremadamente precisas (aun que si sirve para medir valores extremos, lo cual era nuestra meta) y también se ven afectadas por el movimiento.

Fuera de esto no hubo mayores dificultades: la configuración del hardware en Vivado, la comunicación I2C con los tres periféricos, el controlador de la pantalla OLED y los avisos sonoros se desarrollaron sin contratiempos importantes.

## 12. Conclusiones

* Se cumplió el objetivo principal: el prototipo adquiere la señal de fotopletismografía y la temperatura superficial, estima la frecuencia cardíaca y la SpO2, y presenta los resultados en la pantalla OLED junto con avisos sonoros. La frecuencia cardíaca mostró una diferencia aproximada de ±4 BPM frente a un reloj inteligente, y la SpO2 se mantuvo en el rango esperado de 95 % a 100 %.
* La división del trabajo entre el PS y la PL del Zynq resultó adecuada: la lógica programable se encarga de las interfaces físicas (I2C y GPIO) y el procesador ARM concentra el procesamiento de la señal, que es más sencillo de desarrollar y ajustar en C.
* La señal PPG es muy sensible al movimiento. Los filtros de calidad implementados (umbral adaptativo, descarte de intervalos atípicos, correlación entre canales y coherencia de R dentro de la ventana) fueron necesarios para evitar resultados incorrectos, aunque exigen que el usuario permanezca quieto y hacen que se descarten las ventanas con ruido.
* Las ventanas de 8 segundos permiten cálculos más robustos, pero hacen que el sistema necesite entre 16 y 24 segundos para estabilizar el resultado.
* El MLX90614 es útil como indicador de temperatura superficial y para detectar valores extremos, pero las lecturas no miden valores con extrema presicion.
