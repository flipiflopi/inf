# Posibles cambios en el enunciado y cómo adaptarse

Este documento parte de las soluciones preparadas (`NODERED DEFINITIVO .json` y `examen_esp32_limpio.ino`), escritas sobre el examen del año pasado. Para cada cambio que podrían meter, explica **cómo detectarlo** y **qué tocar**, con el código listo para copiar.

> **Regla de oro:** lee el enunciado entero, marca las diferencias con el del año pasado y cambia **solo** eso. Si algo no aparece aquí, busca el caso más parecido.

---

## 0. Antes de tocar nada (5 minutos)

1. **Lee todo y subraya** cada topic, cada nombre de campo JSON, cada tiempo y cada condición de alarma (`>`, `>=`, `<`, Y/O).
2. **Espía el broker** en Node-RED: añade un `mqtt in` con el topic `#` (o `examen/#` o `iot/#`) y un `debug` con el *mensaje completo*. Así ves los topics y formatos reales que usa el sistema del profesor.
3. Compara cada dato con la tabla de valores por defecto:

| Cosa | Año pasado | Dónde se cambia |
|---|---|---|
| Topic de datos del Ej1 | `iot/datos/zip` | `mqtt in` "Datos comprimidos" |
| Topic de alertas del Ej1 | `iot/alertas` | `mqtt out` "Alerta" |
| Campo de temperatura del Ej1 | `payload.medidas.t` | change "Extraer Temperatura" |
| Codificación del Ej1 | msgpack | nodo "msgpack (decodificar)" |
| Topics del Ej2 | `examen/token|config|envio/<HOSTNAME>` | `PREFIJO_TOPIC_*` |
| Petición de token | `{"nombre":"..."}` | `CAMPO_PETICION` / `pide_token()` |
| Respuesta del Ej2 | `{"token","temp","hum"}` | `CAMPO_TOKEN/TEMP/HUM` |
| Mensaje de envío | `{"token","sensor":{"temp","hum"},"nombre","MAC","IP","alarma"}` | `crea_mensaje()` |
| Tiempos | lectura cada 5 s, envío cada 30 s | `PERIODO_*` |
| Condición de alarma | `temp > umbral_temp || hum > umbral_hum` | `taskSensor` |

---

# EJERCICIO 1 – Node-RED

## 1.1 Otra codificación en lugar de msgpack

**Cómo detectarlo:** el enunciado lo dice ("CBOR", "BSON", "gzip", "base64"...). Si no lo dice, mira el debug "1 buffer recibido":
- Si empieza por `<Buffer 82 a7 ...>` o `<Buffer 8x/9x ...>`: probablemente **msgpack**.
- Si empieza por `a2`/`a3`/`bf`: probablemente **CBOR** (también `a1`/`a4`... según el número de campos).
- Si empieza por `1f 8b`: **gzip**.
- Si empieza por `78 9c` / `78 01` / `78 da`: **zlib/deflate**.
- Si es texto con letras, números, `+`, `/` y `=` al final: **base64**.
- Si es texto `{...}`: **JSON plano**, sin compresión.

Siempre se sustituye **solo** el nodo "msgpack (decodificar)". Lo que entra sigue siendo un Buffer y lo que sale tiene que ser un **objeto JS**. Los nodos de antes y de después no cambian.

### CBOR
`node-red-contrib-cbor` **falla con Node 20**. Usa una **function** con la librería `cbor-x`:
1. Nodo function → pestaña **Setup** → **Modules** → *+ add* → módulo `cbor-x`, variable `cborx`.
2. Pestaña **On Message**:
```js
msg.payload = cborx.decode(msg.payload);   // Buffer -> objeto
return msg;
```
Si da error "module not allowed", el administrador tiene desactivados los módulos externos. Instala desde la paleta un nodo que ponga "cbor" y que sea compatible con tu versión de Node.

### gzip / deflate / zlib
Opción A: una function con el módulo `zlib`, que viene con Node. En Setup → Modules: módulo `zlib`, variable `zlib`.
```js
msg.payload = JSON.parse(zlib.gunzipSync(msg.payload).toString());   // gzip
// deflate con cabecera 78 9c: zlib.inflateSync(msg.payload)
// deflate "raw":              zlib.inflateRawSync(msg.payload)
return msg;
```
Opción B: en la paleta busca `gzip`, `zlib` o `compress` e instala un nodo que descomprima. Después, si sale texto, pasa por un nodo **json**.

### base64
Si el payload es texto en base64 (pon el `mqtt in` en **a String**):
```js
const buf = Buffer.from(msg.payload, 'base64');   // texto -> Buffer
msg.tamanos = { binario: buf.length, base64: msg.payload.length };
msg.payload = buf;          // y luego el decodificador real (msgpack/cbor...)
return msg;
```
Si después del base64 viene JSON plano: `msg.payload = JSON.parse(buf.toString());`.
⚠ Con base64 la "compresión" sale **negativa** (base64 ocupa un ~33 % más). Es correcto, explícalo si te preguntan.

### BSON
Una function con el módulo `bson`, variable `bson`:
```js
msg.payload = bson.deserialize(msg.payload);
return msg;
```

### Protobuf
Necesita el archivo `.proto` (te lo tendrían que dar). Instala `node-red-contrib-protobuf`: nodo *protobuf file* con la ruta del `.proto` y nodo *decode* con el tipo del mensaje.

### JSON plano (sin compresión)
Sustituye msgpack por un nodo **json** (Action: *Always convert to JavaScript Object*). Con el `mqtt in` en Buffer, el nodo json también lo convierte. La compresión saldrá 0 %.

### Doble capa (por ejemplo gzip + base64, o msgpack dentro de base64)
Encadena los decodificadores en orden inverso al de la codificación: primero base64 → Buffer, después el descompresor. El tamaño "binario" es el de lo que llega por MQTT, es decir, el primero.

## 1.2 Cambian los campos del JSON
- Para saber la ruta exacta: **debug "2 decodificado" → pasa el ratón por el campo → icono "Copy path"** → pégalo en el change "Extraer Temperatura" (campo *to*, tipo `msg.`).
- Algunos casos:
  - `{"temp":21}` → `payload.temp`
  - `{"datos":{"temperatura":21}}` → `payload.datos.temperatura`
  - `{"sensores":[{"t":21},{"t":22}]}` → `payload.sensores[0].t`
  - El nombre del campo tiene espacios o guiones → `payload["temp-1"]`
- **En otra unidad**: si viene en décimas (`215` = 21,5 ºC), pon el change en **JSONata**: `payload.medidas.t / 10`. Si viene en Fahrenheit: `(payload.medidas.t - 32) / 1.8`. Si piden mostrar Fahrenheit: `payload.medidas.t * 1.8 + 32`.
- **Varias variables a mostrar** (presión, luz, CO2...): copia el change "Extraer Humedad" y cambia la ruta y el `topic`. Conéctalo a un gauge nuevo o a la gráfica: cada `topic` sale como una serie distinta.

## 1.3 Cambian los topics
- **Topic de datos distinto**: solo el `mqtt in`.
- **Varios dispositivos con wildcard** (`iot/datos/+`): el `mqtt in` con `+`. Después, un **switch** sobre `msg.topic` (por ejemplo, "contains" `disp1`) para separarlos. En la gráfica, pon el change para que haga `topic = msg.topic` y así sale una serie por dispositivo.
- **El topic de alerta lleva tu nombre o hostname** (`iot/alertas/ivan`): cámbialo en el `mqtt out`. Si tiene que ser dinámico, deja vacío el campo topic del `mqtt out` y en el change "Mensaje alerta" añade `set msg.topic` = `"iot/alertas/" & "ivan"` (JSONata).
- **Retain / QoS**: en el `mqtt out`, *Retain = true* o *QoS = 1* si lo piden.
- ⚠ El topic configurado en el `mqtt out` **tiene prioridad** sobre `msg.topic`. Si quieres usar `msg.topic`, deja vacío el del nodo.

## 1.4 Cambia la fórmula de compresión
| Si piden | Expresión (JSONata en el change "% Compresión") |
|---|---|
| % de compresión (año pasado) | `(1 - tamanos.binario / tamanos.json) * 100` (ya está calculada en `tamanos.compresion`) |
| Ratio de compresión | `tamanos.json / tamanos.binario` (por ejemplo, 1.22) |
| % de tamaño respecto al original | `tamanos.binario / tamanos.json * 100` |
| Bytes ahorrados | `tamanos.json - tamanos.binario` |

Con **2 decimales**: `$round(..., 2)`.

**Si exigen medirlo "con el nodo json"** (como sugería el enunciado): tras msgpack → nodo **json** (*Always convert to JSON String*) → change `set msg.tamanos.json` = `$length(payload)` (JSONata) → otro nodo **json** (*Always convert to JavaScript Object*) → el resto. El resultado es el mismo que con mi function, salvo si hay tildes o caracteres especiales: `$length` cuenta caracteres y `Buffer.byteLength` cuenta bytes. Si hay ñ, tildes o º, di cuál usas.

## 1.5 Cambia la alarma
| Variante | Cómo |
|---|---|
| `>=` en vez de `>` | switch "¿T > umbral?" → regla `>=` |
| Alarma por **debajo** del umbral | regla `<` |
| Alarma también por humedad | conecta "Extraer Humedad" a otro switch con `global.umbral_hum` y su propio slider/change |
| Dos umbrales (mín y máx) | switch con la regla `is between` (`global.umin` y `global.umax`) → salida "normal"; *otherwise* → alarma. O dos reglas `<` y `>` |
| Alarma **solo una vez** (no repetir mientras dure) | después del switch, en lugar de ir directo al `mqtt out`: change `set msg.alarma` = `true`/`false` en cada rama → nodo **filter** (rbe), modo *block unless value changes*, propiedad `msg.alarma` → switch `msg.alarma == true` → alerta. Así solo se envía en el cambio de normal a alarma |
| Mandar también **"fin de alarma"** | lo mismo que arriba, y en la rama `false` envía `{"alarma":false,...}` al mismo topic |
| Formato concreto del mensaje de alerta | edita el change "Mensaje alerta" (JSONata). Ejemplo: `{"alumno":"Ivan Perez","temp":payload,"umbral":$globalContext("umbral"),"hora":$now()}` |
| Alerta como texto plano | change a `"ALARMA " & payload` (tipo JSONata) o tipo *string* |
| Histéresis (por ejemplo, 1 ºC) | function: `let a = context.get('a')||false; const u = global.get('umbral'); a = a ? msg.payload > u-1 : msg.payload > u; context.set('a',a); msg.alarma=a; return msg;` |
| Umbral guardado en **flow** (no en global) | ya se guarda en los dos sitios; en el switch cambia `global.umbral` por `flow.umbral` |
| Alarma visual llamativa | nodo **ui-notification** (Dashboard 2) conectado a la rama de alarma (popup), o un **ui-template** con color (abajo) |

Texto con color en Dashboard 2 (**ui-template**, en vez del ui-text "Estado alarma"):
```html
<p :style="{color: msg.payload && msg.payload.includes('ALARMA') ? 'red' : 'green', fontWeight: 'bold'}">
  {{ msg.payload }}
</p>
```

## 1.6 Cambia la entrada del umbral
- **Entrada numérica en vez de slider**: nodo **ui-text-input** con *Mode = number*. En versiones recientes también existe **ui-number-input**. Su salida va al mismo change "Guardar umbral". ⚠ El ui-text-input envía texto: añade en el change "Guardar umbral" una regla JSONata `$number(payload)`.
- **Desplegable**: **ui-dropdown** con las opciones 20/25/30 (valor numérico).
- **Rango distinto** (0–100, pasos de 0.1): doble clic en el slider → min/max/step.
- **Umbral inicial distinto**: inject "Umbral inicial 30" → payload.
- **El umbral se envía por MQTT** (lo publica el profesor): `mqtt in` en ese topic → (nodo json si llega como texto) → change "Guardar umbral".

## 1.7 Más cosas en el dashboard
| Piden | Nodo / cómo |
|---|---|
| Gráfica | ya está (ui-chart); conecta más changes para más series |
| Tabla con los últimos valores | **ui-table**: function que mantiene un array en contexto: `let a=flow.get('hist')||[]; a.unshift({hora:new Date().toLocaleTimeString('es-ES'),t:msg.payload}); a=a.slice(0,10); flow.set('hist',a); msg.payload=a; return msg;` |
| Media de los últimos N | nodo **smooth** (`node-red-node-smooth`, *mean over N*) o una function con un array en contexto |
| Máximo/mínimo | function: `let m=flow.get('max'); if(m===undefined||msg.payload>m){m=msg.payload;flow.set('max',m)} msg.payload=m; return msg;` |
| Contador de mensajes o de alarmas | function: `let c=(flow.get('n')||0)+1; flow.set('n',c); msg.payload=c; return msg;` |
| Aviso si **no llegan datos** en X s | nodo **trigger**: *send nothing*, *then wait for 60 s* y *extend delay if new message arrives*, *then send "Sin datos"* → ui-text |
| Botón que haga algo (reset, enviar) | **ui-button** → change/función correspondiente |
| Una página o grupo nuevo | en el nodo ui → Group → *Add new ui-group* (y página) |
| LED de estado | no hay ui-led básico en Dashboard 2: usa el ui-template de color de arriba |

## 1.8 Hacer algo más con los datos
| Piden | Cómo |
|---|---|
| Republicar el JSON decodificado en otro topic | después de msgpack → `mqtt out` (sale como JSON) |
| Volver a codificar y publicar | objeto → nodo **msgpack** (si le llega un objeto, codifica) → `mqtt out` |
| Guardar en MongoDB | nodo **mongodb4** (ya tienes una config "mongodb local"): Collection `datos`, Operation `insertOne`, y `msg.payload` = documento (envuelto en array: `[payload]` si lo pide la versión) |
| Guardar en un archivo CSV | change → `payload` = `$now() & ";" & payload` → nodo **file** (append, add newline) |
| Endpoint HTTP con el último valor | `http in` (GET `/ultimo`) → change `payload` = `$flowContext("ultimo")` → `http response`. Guarda el valor con change `set flow.ultimo` |
| Alerta por Telegram | nodo **telegram sender** (ya tienes un bot): `msg.payload = {chatId: <id>, type:'message', content:'ALARMA ' + t}` |
| Limitar la frecuencia | nodo **delay** → *Rate limit*, 1 msg cada N s |

## 1.9 Problemas del entorno
- **Node-RED del laboratorio, no el tuyo**: importa el `.json`, instala `node-red-node-msgpack` y `@flowfuse/node-red-dashboard` desde la paleta y pon las credenciales del broker. El dashboard está en `http://<host>:1880/dashboard/examen`.
- **El laboratorio solo tiene el dashboard antiguo** (`node-red-dashboard`, `/ui`): instala Dashboard 2 desde la paleta (pueden convivir). Si no te dejan, importa `examen_Jose.json` original (de tu carpeta `Examen Jose`), que es del dashboard antiguo.
- **"Algunos nodos ya existen"** al importar → **Ver nodos… → Importar seleccionado** sin tocar nada. Nunca "Importar copia" ni "reemplazar" el broker.
- **"multiple pages configured with the same URL"** → engranaje → *no utilizado* → borra los ui-page/ui-group que tengan 0 → Deploy Full.

---

# EJERCICIO 2 – ESP32

Todo lo que viene a continuación se cambia en `examen_esp32_limpio.ino`.

## 2.1 Topics
| Variante | Qué tocar |
|---|---|
| Otro prefijo (`uma/examen/token/`) | `PREFIJO_TOPIC_*` |
| El hostname va **en medio o al final** (`examen/<HOST>/token`) | en `taskMQTT`, cambia las líneas `topic_x = PREFIJO + ID_PLACA` por `topic_token = "examen/" + ID_PLACA + "/token";` (lo mismo con config y envío) |
| Hay que usar el prefijo `infind/` | añádelo a los prefijos: `"infind/examen/token/"` |
| Topic de **alarmas separado** (`examen/alarma/<HOST>`) | añade `String topic_alarma;` (global), `topic_alarma = "examen/alarma/" + ID_PLACA;` en `taskMQTT`, y en `taskSensor`: `publica(alarma ? topic_alarma : topic_envio, crea_mensaje(temp, hum, alarma));` |
| La respuesta llega en el **mismo topic** de la petición | pon `PREFIJO_TOPIC_CONFIG` igual que `PREFIJO_TOPIC_TOKEN`. Recibirás tu propia petición, pero el código la ignora porque no lleva `token` |
| El identificador es la **MAC** en vez del hostname | `ID_PLACA = WiFi.macAddress(); ID_PLACA.replace(":", "");` |
| Topics en minúsculas | `ID_PLACA.toLowerCase();` |

## 2.2 La petición de token
| Variante | Código en `pide_token()` |
|---|---|
| Campo `clave` en vez de `nombre` | `CAMPO_PETICION = "clave";` y `NOMBRE` = la clave que te den |
| Nombre **y** clave | añade `json["clave"] = "XXXX";` debajo de la línea del nombre |
| Añadir MAC, IP o hostname | `json["MAC"] = WiFi.macAddress(); json["IP"] = WiFi.localIP().toString(); json["id"] = ID_PLACA;` |
| Texto plano en vez de JSON | `mqtt_client.publish(topic_token.c_str(), NOMBRE.c_str());` |
| Solo pedirlo una vez (sin reintentos) | `REINTENTO_TOKEN_MS = 4000000000UL;` |

## 2.3 La respuesta de configuración
| Variante | Cambio en `procesa_mensaje()` |
|---|---|
| Otros nombres (`temp_max`, `t_max`, `umbral_temp`...) | `CAMPO_TEMP` / `CAMPO_HUM` |
| **Anidados** (`{"token":..,"umbrales":{"temp":27,"hum":70}}`) | `umbral_temp = json["umbrales"]["temp"].as<float>(); umbral_hum = json["umbrales"]["hum"].as<float>();` |
| Números **entre comillas** (`"temp":"27"`) | `umbral_temp = json[CAMPO_TEMP].as<String>().toFloat();` (funciona con número y con texto) |
| Token numérico | ya funciona: `as<String>()` lo convierte |
| La respuesta trae **tiempos** (`"periodo":10`) | quita `const` a `PERIODO_MUESTREO_MS`/`PERIODO_ENVIO_MS` y añade `if (json["periodo"].is<float>()) PERIODO_ENVIO_MS = json["periodo"].as<float>() * 1000;` |
| Umbrales **mínimos** (`temp_min`, `hum_min`) | variables `umbral_temp_min`/`umbral_hum_min`, léelas igual y añádelas a la condición de alarma (2.5) |
| Respuesta de **error** (`{"error":"..."}`) | al principio del parseo: `if (!json["error"].isNull()) { Serial.println(json["error"].as<String>()); return; }` y la petición se repite sola |
| El token **caduca** o llega uno nuevo más tarde | ya funciona: cada mensaje nuevo en config actualiza el token y los umbrales |
| Respuesta en **texto plano** (solo el token) | en vez de `return` cuando falla `deserializeJson`: `token = mensaje; autenticado = true; xSemaphoreGive(semConfigRecibida); return;` (dentro de `if (!autenticado)`) |
| Hay que **confirmar** que se recibió (ack) | en el callback (ya tiene el mutex): `mqtt_client.publish(("examen/ack/" + ID_PLACA).c_str(), "{\"ok\":true}");` |

## 2.4 Tiempos
| Variante | Cambio |
|---|---|
| Otro periodo de lectura o de envío | `PERIODO_MUESTREO_MS`, `PERIODO_ENVIO_MS` |
| Envío periódico **siempre**, y alarma además | sustituye el `if` de envío: `if (alarma) publica(...); if (millis()-ultimo_envio >= PERIODO_ENVIO_MS) { publica(...); ultimo_envio = millis(); }` |
| Alarma **solo una vez** al entrar en alarma (no cada 5 s) | `static bool alarma_ant = false; bool flanco = alarma && !alarma_ant; alarma_ant = alarma; if (flanco || millis()-ultimo_envio >= PERIODO_ENVIO_MS) {...}` |
| Avisar también al **salir** de la alarma | `bool cambio = (alarma != alarma_ant);` y enviar si hay `cambio` |
| Enviar la alarma cada X s (distinto de la lectura) | segundo contador `ultimo_envio_alarma` con su propio periodo |

## 2.5 Condición de alarma (`taskSensor`)
| Variante | Código |
|---|---|
| Año pasado | `bool alarma = (temp > umbral_temp) || (hum > umbral_hum);` |
| Solo temperatura | `bool alarma = temp > umbral_temp;` |
| Las **dos** a la vez (Y) | `(temp > umbral_temp) && (hum > umbral_hum)` |
| `>=` | cambia `>` por `>=` |
| Con mínimos | `temp > umbral_temp || temp < umbral_temp_min || hum > umbral_hum || hum < umbral_hum_min` |
| Alarma **por variable** | dos booleanos `alarma_temp`, `alarma_hum` y en el JSON `json["alarma"]["temp"]=alarma_temp; json["alarma"]["hum"]=alarma_hum;` |
| Histéresis de 1 ºC | `static bool a=false; a = a ? (temp > umbral_temp-1) : (temp > umbral_temp);` |
| Hay que esperar N lecturas seguidas | `static int n=0; n = cond ? n+1 : 0; bool alarma = n >= 3;` |

## 2.6 Formato del mensaje (`crea_mensaje()`)
| Variante | Código |
|---|---|
| Otros nombres de campo | constantes `CAMPO_*` (por ejemplo, `CAMPO_MAC = "mac"`) |
| Plano, sin `sensor` | `json["temp"] = temp; json["hum"] = hum;` en lugar de las dos líneas de `CAMPO_SENSOR` |
| Estado en texto | `json["estado"] = alarma ? "alarma" : "normal";` |
| Tipo de mensaje | `json["tipo"] = alarma ? "alarma" : "periodico";` |
| Redondear a 1 decimal | `json[...] = round(temp * 10) / 10.0;` |
| Hostname | `json["id"] = ID_PLACA;` |
| Contador | `static unsigned long seq = 0; json["seq"] = ++seq;` |
| Tiempo desde el arranque | `json["uptime"] = millis() / 1000;` |
| Señal WiFi | `json["rssi"] = WiFi.RSSI();` |
| **Fecha y hora real** (NTP) | en `taskMQTT` después de `conecta_wifi()`: `configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org");`. En `crea_mensaje`: `json["timestamp"] = (long)time(nullptr);`. Con texto: `struct tm t; getLocalTime(&t); char b[25]; strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &t); json["fecha"] = b;` |
| Umbrales incluidos | `json["umbral_temp"] = umbral_temp; json["umbral_hum"] = umbral_hum;` |
| Fahrenheit | `json["temp_f"] = temp * 1.8 + 32;` |
| Índice de calor / punto de rocío | `dht.computeHeatIndex(temp, hum, false)` / `dht.computeDewPoint(temp, hum, false)` |
| Media de N lecturas antes de enviar | acumula en `taskSensor` (`suma_t += temp; n++;`) y envía `suma_t / n`; luego pon las variables a 0 |
| Mensaje de error del sensor | en la rama de fallo del DHT: `publica(topic_envio, "{\"token\":\"" + token + "\",\"error\":\"DHT\"}");` |

## 2.7 Más elementos FreeRTOS
### Temporizador (software timer) en vez de `vTaskDelayUntil`
```cpp
TaskHandle_t hSensor;                                  // global
void cbTimer(TimerHandle_t t) { xTaskNotifyGive(hSensor); }   // no leer el DHT aquí dentro
// setup: xTaskCreate(taskSensor, "Sensor", 6144, NULL, PRIO_SENSOR, &hSensor);
// taskSensor, después del semáforo:
TimerHandle_t tm = xTimerCreate("lectura", pdMS_TO_TICKS(PERIODO_MUESTREO_MS), pdTRUE, NULL, cbTimer);
xTimerStart(tm, 0);
while (true) {
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);           // espera al tick del timer
  /* ...lectura, alarma y envío igual que ahora... */
}                                                     // y quita el vTaskDelayUntil
```
### Cola: el sensor manda las lecturas y la tarea MQTT publica
```cpp
struct Lectura { float temp; float hum; bool alarma; };
QueueHandle_t cola;                                   // setup: cola = xQueueCreate(10, sizeof(Lectura));
// taskSensor, en lugar de publica(...):
Lectura l = {temp, hum, alarma};  xQueueSend(cola, &l, 0);
// taskMQTT, dentro del while, antes de mqtt_client.loop() (ya con el mutex cogido):
Lectura l;
while (autenticado && xQueueReceive(cola, &l, 0) == pdTRUE)
  mqtt_client.publish(topic_envio.c_str(), crea_mensaje(l.temp, l.hum, l.alarma).c_str());
```
### Crear la tarea del sensor solo al recibir el token (sin semáforo)
En `procesa_mensaje`, dentro de `if (!autenticado)`: `xTaskCreate(taskSensor, "Sensor", 6144, NULL, PRIO_SENSOR, NULL);`. Quítala del `setup()` y quita el `xSemaphoreTake` de `taskSensor`.
### Tarea para un botón (BOOT = GPIO 9 en el C3)
```cpp
void taskBoton(void *p) {
  pinMode(9, INPUT_PULLUP);
  bool ant = HIGH;
  while (true) {
    bool b = digitalRead(9);
    if (ant == HIGH && b == LOW) { /* pulsado: p.ej. enviar ya / reconocer alarma */ }
    ant = b;
    vTaskDelay(pdMS_TO_TICKS(30));    // antirrebote
  }
}
// setup: xTaskCreate(taskBoton, "Boton", 3072, NULL, 1, NULL);
```

## 2.8 MQTT
| Variante | Código |
|---|---|
| **LWT / estado online-offline** | en `conecta_mqtt()`: `mqtt_client.connect(ID_PLACA.c_str(), mqtt_user, mqtt_pass, topic_estado.c_str(), 1, true, "{\"online\":false}")` y justo después: `mqtt_client.publish(topic_estado.c_str(), "{\"online\":true}", true);` (con `topic_estado = "examen/estado/" + ID_PLACA`) |
| Mensajes **retenidos** | `mqtt_client.publish(topic, msg, true);` (tercer parámetro) |
| Suscripción QoS 1 | `mqtt_client.subscribe(topic, 1);` (PubSubClient solo **publica** con QoS 0) |
| Mensajes grandes | `setBufferSize(1024)` ya está; súbelo a 2048 si hace falta |
| **Comandos** del servidor (LED, reinicio, umbrales) | suscríbete a `examen/cmd/<HOST>` en `conecta_mqtt()` y en `procesa_mensaje` añade antes del `return` del topic: `if (String(topic) == topic_cmd) { /* parsear y actuar */ return; }` |
| Reiniciar por comando | `ESP.restart();` |

## 2.9 LED RGB (GPIO 8)
```cpp
#define LED_PIN 8
rgbLedWrite(LED_PIN, 40, 0, 0);   // rojo   (alarma)      — o neopixelWrite (obsoleto pero funciona)
rgbLedWrite(LED_PIN, 0, 20, 0);   // verde  (normal)
rgbLedWrite(LED_PIN, 0, 0, 30);   // azul   (esperando token)
rgbLedWrite(LED_PIN, 0, 0, 0);    // apagado
```
Ponlo en `taskSensor` después de calcular `alarma`. Para parpadear durante la alarma: alterna rojo y apagado en cada lectura.

## 2.10 Que el envío sea por HTTP/REST en vez de MQTT
```cpp
#include <HTTPClient.h>
bool post(const String &url, const String &json) {
  HTTPClient http;
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(json);
  Serial.println(DEBUG_STRING + "HTTP " + String(code) + " " + http.getString());
  http.end();
  return code >= 200 && code < 300;
}
// en taskSensor:  post("http://<servidor>:1880/api/envio", crea_mensaje(temp, hum, alarma));
```
Si es GET: `http.begin(url); int code = http.GET(); String r = http.getString();`. La autenticación puede ir en una cabecera: `http.addHeader("Authorization", "Bearer " + token);`.

## 2.11 Hardware
| Problema | Solución |
|---|---|
| DHT en otro pin | `DHT_PIN` (evita 2, 8 y 9 en el C3: arranque y LED) |
| DHT22 en vez de DHT11 | `dht.setup(DHT_PIN, DHTesp::DHT22);` |
| `Fallo DHT11: TIMEOUT` | cableado (VCC 3V3, GND, DATA) o pin. Desenchufa el USB antes de tocar cables |
| Monitor serie vacío | USB CDC On Boot = Enabled, 115200; pulsa RESET |
| No compila `JsonDocument` | ArduinoJson 6: usa `DynamicJsonDocument json(1024);` o actualiza a la v7 |
| Ya no compila `neopixelWrite` | `rgbLedWrite` (core 3.x) |

## 2.12 Errores de conexión (monitor serie)
| Mensaje | Causa |
|---|---|
| Puntos infinitos en "Conectando a" | SSID o contraseña mal, o WiFi de 5 GHz (el C3 solo usa 2,4 GHz) |
| `rc=-2` | no llega al broker: servidor o puerto mal, o no hay red |
| `rc=4` / `rc=5` | usuario o contraseña MQTT mal, o sin permiso para ese topic |
| Se conecta y desconecta en bucle | **clientId repetido** (otra placa o un Node-RED con el mismo id). Usa el hostname, como está |
| No llega el token | topic de config mal, o el servidor no reconoce la petición (formato/campo). Mira con Node-RED `examen/#` |
| Publica pero no se ve | `publish` devuelve false: mensaje mayor que el buffer o desconectado |

---

# Simulador del "servidor del profesor" (para probar el Ej2)
Ya está hecho en la carpeta `simulacion_ej2/`, con su README:
- un flujo de Node-RED que responde al token y valida cada envío;
- el proyecto de Wokwi (ESP32-C3 simulado).

Usa `broker.hivemq.com` porque desde el broker de la UMA no se pueden leer `examen/token` ni `examen/envio`, y Wokwi no llega a `iot.ac.uma.es`.

## Lo que se sabe del servidor REAL (observado el 30/11/2026)
- Petición: `{"nombre":"..."}` en `examen/token/<HOST>`.
- Respuesta en `examen/config/<HOST>`: `{"nombre":"<lo que mandaste>","token":"<12 caracteres aleatorios>","temp":25,"hum":80}`.
  - El `.ino` ya la entiende: ignora el campo `nombre` que viene de vuelta.
  - Con umbrales 25 °C y 80 % es fácil que salte la alarma por temperatura en el laboratorio. Es normal: entonces publica cada 5 s.
- El servidor responde a cualquier nombre y guarda las peticiones. **Usa tu nombre real.**

## Variante "v3" vista en el broker (por si te toca)
Topic de respuesta: `examen/v3/conf/<HOST>`, con este formato:
`{"alumno":"...","token":"...","t_max":26,"h_max":80,"ts_muestreo":10,"ts_envio":31,"modo":"normal","silencio_s":15}`

Cambios en el `.ino`:

| Qué | Cambio |
|---|---|
| Topics | `PREFIJO_TOPIC_CONFIG = "examen/v3/conf/"`. El de token y el de envío probablemente sean `examen/v3/...`: mira el enunciado. |
| Petición | probablemente `CAMPO_PETICION = "alumno"` |
| Umbrales | `CAMPO_TEMP = "t_max"; CAMPO_HUM = "h_max";` |
| Tiempos (en **segundos**) | quita `const` a `PERIODO_MUESTREO_MS`/`PERIODO_ENVIO_MS` y en `procesa_mensaje()`: `if (json["ts_muestreo"].is<float>()) PERIODO_MUESTREO_MS = json["ts_muestreo"].as<float>()*1000; if (json["ts_envio"].is<float>()) PERIODO_ENVIO_MS = json["ts_envio"].as<float>()*1000;` |
| `modo` / `silencio_s` | depende del enunciado. Por ejemplo, "silencio" puede significar no repetir la alarma durante `silencio_s` segundos: guarda `millis()` del último envío por alarma y no envíes otra hasta que pasen `silencio_s*1000` ms. |

---

# Checklist final antes de entregar
- [ ] **Ej1:** el dashboard muestra la temperatura, la compresión, el umbral y el estado de la alarma, y se actualiza con cada mensaje.
- [ ] **Ej1:** bajando el slider por debajo de la temperatura salta la alarma y llega un mensaje a `iot/alertas` (compruébalo con un `mqtt in` + `debug`).
- [ ] **Ej2:** en el monitor serie aparece el token y los envíos salen cada 30 s sin alarma y cada 5 s con alarma.
- [ ] **Ej2:** el JSON publicado tiene **exactamente** los campos y nombres del enunciado (mayúsculas incluidas: `MAC`, `IP`).
- [ ] **Ej2:** apaga la WiFi o el broker un momento y comprueba que se reconecta solo.
- [ ] Cambia `NOMBRE` por el tuyo.
