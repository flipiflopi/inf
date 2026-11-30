# Simulación del Ej2 sin ESP32 (Wokwi + Node-RED)

Sirve para probar el `.ino` del Ej2 de principio a fin sin placa ni examen real:

```
Wokwi (ESP32-C3 + DHT22 simulados) ──MQTT──► broker.hivemq.com ◄──MQTT── Node-RED "Simulador servidor Ej2"
        pide token, mide, publica                                    responde token + umbrales y VALIDA los envíos
```

> **Estado (30/11/2026):** el simulador de Node-RED está probado de principio a fin con una placa falsa en Python (sección final). En Wokwi el `.ino` compila y conecta a la WiFi, pero la conexión MQTT desde la versión gratuita da `rc=-4` (timeout), tanto con el broker de la UMA como con HiveMQ: es un límite de la pasarela de red de Wokwi. Si te pasa, prueba con la placa falsa en Python.

## Por qué no usa el broker de la UMA
- Con el usuario `infind`, el broker `iot.ac.uma.es` **no deja leer** `examen/token/...` ni `examen/envio/...`. Solo el profesor los ve.
- Wokwi **no llega** a `iot.ac.uma.es`. La WiFi funciona, pero MQTT da `rc=-4` (timeout).

Por eso la simulación usa:
- el broker público `broker.hivemq.com:1883`, sin usuario;
- los topics `infsim-7k3q/examen/token|config|envio/<HOSTNAME>`. El prefijo raro evita mezclarse con otra gente del broker público.

## 1. Node-RED: importar el simulador
1. Menú ☰ → Importar → `simulador_servidor_ej2.json`.
   - Si avisa de nodos que ya existen: **Ver nodos… → Importar seleccionado**.
   - No marques el `ui-base` ni el tema existentes.
2. Desplegar.
3. Pulsa el inject **"Config simulador"**. Se lanza solo al desplegar.
4. Abre el dashboard en `http://localhost:1880/dashboard/simulador-ej2`.
   - Desde ahí cambias los umbrales y pulsas "Reenviar config".
   - En la tabla ves cada mensaje de la placa con **OK** o el error encontrado:
     - falta un campo o el tipo es incorrecto;
     - el token no es el que se dio;
     - la alarma no es coherente con los umbrales;
     - el intervalo entre mensajes no es el esperado (~5 s con alarma, ~30 s sin alarma);
     - el mensaje trae campos de más.

## 2. Wokwi: simular la placa
1. Abre https://wokwi.com/projects/new/esp32-c3. No hace falta cuenta.
2. Copia `wokwi/sketch.ino` en la pestaña `sketch.ino`.
3. Copia `wokwi/diagram.json` en la pestaña `diagram.json`.
4. Crea la pestaña `libraries.txt`: flecha ▾ junto a las pestañas → *New file…*. Pega dentro `wokwi/libraries.txt`.
5. Pulsa ▶.
   - Sin cuenta hay **cola de compilación**, que tarda unos minutos.
   - La simulación va más lenta que la realidad. Mira el % arriba a la derecha.
6. En el monitor serie debe salir:
   `WiFi OK` → `Conectado al broker` → `Peticion de token` → `Token=PRUEBA123 umbral_temp=25 umbral_hum=60` → `T=.. H=..` → `Publicado ...`
7. Para forzar la alarma, haz clic en el DHT22 durante la simulación y sube la temperatura o la humedad por encima del umbral. Debe publicar cada 5 s.

## Diferencias de `wokwi/sketch.ino` con `examen_esp32_limpio.ino`
Solo cambian estas líneas, y cada una lleva un comentario con el valor del examen:

| Línea | Wokwi | Examen |
|---|---|---|
| `ssid` / `password` | `Wokwi-GUEST` / `""` | `infind` / `1518wifi` |
| `mqtt_server` | `broker.hivemq.com` | `iot.ac.uma.es` |
| `mqtt_user` / `mqtt_pass` | `NULL` / `NULL` | `infind` / `zancudo` |
| `PREFIJO_TOPIC_*` | `infsim-7k3q/examen/...` | `examen/...` |
| `dht.setup(...)` | `DHTesp::DHT22` (Wokwi no tiene DHT11) | `DHTesp::DHT11` |

**En el examen usa `examen_esp32_limpio.ino` o `examen_esp32_final.ino`, no este.**

## Probar sin Wokwi (Python)
Con `pip install paho-mqtt` puedes hacer de "placa" desde el PC:
```python
import json, paho.mqtt.client as mqtt
c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2); c.connect("broker.hivemq.com", 1883)
c.publish("infsim-7k3q/examen/token/esp32c3-TEST", json.dumps({"nombre": "Ivan Perez"}))
```
