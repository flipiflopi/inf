# Informática Industrial – Prueba de mínimos

Soluciones preparadas para la prueba de conocimientos mínimos (GIERM, UMA).

## Documentación

- [Guía del examen](docs/GUIA_EXAMEN_MINIMOS.pdf): plan de tiempo, los dos ejercicios, troubleshooting y chuleta.
- [Tutorial Node-RED a mano (Ej1)](docs/TUTORIAL_NodeRED_a_mano_Ej1.pdf): cómo montar el flujo nodo a nodo.

## Ejercicio 1 – Node-RED (msgpack)

`examen_nodered_ej1_msgpack.json` → Menú ☰ → Import → pegar → Deploy.

- Nodos necesarios: `node-red-node-msgpack` y `@flowfuse/node-red-dashboard` (Dashboard 2).
- En el **mqtt in** pon el topic `iot/datos/zip` y la salida **a Buffer**.
- En el **mqtt out** de la alarma pon el topic `iot/alertas`.
- En el nodo broker pon el usuario `infind` y la contraseña `zancudo`. Al importar no se cargan las credenciales.
- Dashboard: `https://<tu-node-red>/dashboard/examen`.

## Ejercicio 2 – ESP32-C3 + FreeRTOS + DHT11 + MQTT

| Carpeta | Qué es |
|---|---|
| `examen_esp32_limpio/` | **Versión para el examen**: sin comentarios, solo marcas `>>> AJUSTAR` |
| `examen_esp32_final/` | La misma versión explicada línea a línea |
| `examen_esp32_explicado/`, `examen_esp32_dht11_mqtt/` | Versiones anteriores |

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
