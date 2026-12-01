# Informática Industrial – Prueba de mínimos

Soluciones preparadas para la prueba de conocimientos mínimos (GIERM, UMA).

## Documentación

- [Guía del examen](docs/GUIA_EXAMEN_MINIMOS.pdf): plan de tiempo, los dos ejercicios, troubleshooting y chuleta.
- [Tutorial Node-RED a mano (Ej1)](docs/TUTORIAL_NodeRED_a_mano_Ej1.pdf): cómo montar el flujo nodo a nodo.
- **[Posibles cambios en el enunciado](VARIANTES_EXAMEN.md)**: otras codificaciones, topics, alarmas y formatos, y FreeRTOS con timer o cola, LWT, NTP, HTTP… con el código para adaptarse.

## Ejercicio 1 – Node-RED (msgpack)

| Archivo | Qué es |
|---|---|
| `NODERED DEFINITIVO .json` | **Flujo principal**, probado con datos reales. Topics `iot/datos/zip` → `iot/alertas`. Página `/dashboard/examen` |
| `examen_Jose_DASHBOARD2.json` | De respaldo: el flujo del examen del año pasado convertido a Dashboard 2. Página `/dashboard/examen-jose` |

Para importarlo: Menú ☰ → Import → pegar → Import → Deploy.

- **Importa solo uno de los dos**, o desactiva el otro. Si no, cada alarma se publica dos veces.
- Necesitas los nodos `node-red-node-msgpack` y `@flowfuse/node-red-dashboard` (Dashboard 2).
- En el broker pon el usuario `infind` y la contraseña `zancudo`. Las credenciales no se importan.
- Si te avisa de que algunos nodos ya existen: **Ver nodos… → Importar seleccionado** sin tocar nada. Nunca «Importar copia» ni «reemplazar» el broker.
- La chuleta para cuando algo falla está en el comentario "leer" del flujo principal: doble clic o pestaña Info.
- El de respaldo solo funciona en el Node-RED donde se exportó, porque no incluye ui-base ni tema.

## Ejercicio 2 – ESP32-C3 + FreeRTOS + DHT11 + MQTT

| Carpeta | Qué es |
|---|---|
| `examen_esp32_limpio/` | **Versión para el examen**: sin comentarios, solo marcas `>>> AJUSTAR` |
| `examen_esp32_final/` | La misma versión explicada línea a línea |
| `examen_v2_corregido/` | **Examen real 30/11/2026 (v2)** corregido: topics `examen/v2/solicitud`, `configura`, `envio`, `{"nombre","id"}`, `temp_max`/`hum_max`, intervalos `sample_interval_s`/`periodic_interval_s` leídos de la config y modo `eco`/`normal` |

Placa: **ESP32C3 Dev Module**, con USB CDC On Boot en *Enabled* y el monitor serie a 115200.
Librerías: PubSubClient, ArduinoJson (v7) y DHT sensor library for ESPx.

Flujo:
1. Se suscribe a `examen/config/<HOSTNAME>`.
2. Publica `{"nombre":"..."}` en `examen/token/<HOSTNAME>` y lo repite cada 5 s hasta recibir respuesta.
3. Recibe `{"token":"...","temp":27,"hum":70}`.
4. Lee el DHT11 cada 5 s. Si hay alarma, envía en ese momento; si no, cada 30 s. Publica en `examen/envio/<HOSTNAME>`:
   `{"token","sensor":{"temp","hum"},"nombre","MAC","IP","alarma"}`

### Probar sin el sistema del profesor
Con un inject de Node-RED publica `{"token":"PRUEBA123","temp":20,"hum":80}` en `examen/config/<HOSTNAME>`.
Para forzar la alarma, pon `temp` por debajo de la temperatura real.

**Sin placa:** la carpeta [`simulacion_ej2/`](simulacion_ej2/README.md) tiene:
- el proyecto de Wokwi, con un ESP32-C3 simulado en el navegador;
- un flujo de Node-RED que hace de servidor del profesor y valida cada mensaje.
