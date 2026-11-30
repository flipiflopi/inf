/*
 * ############################################################################
 *  EXAMEN DE MÍNIMOS - EJERCICIO 2  ·  VERSIÓN FINAL EXPLICADA
 *  ESP32 + FreeRTOS + DHT11 + MQTT con autenticación (token + umbrales)
 * ############################################################################
 *
 *  SUPUESTO: NO tengo enunciado de este año, solo un RESUMEN de alto nivel
 *  de lo que cae, y ese resumen coincide con el examen de Jose (igual que el
 *  de Node-RED, que es idéntico). Así que se programa el examen de Jose TAL
 *  CUAL (topics, campos "token"/"temp"/"hum", 5 s / 30 s) + correcciones:
 *    - mutex para el cliente MQTT (Jose no lo tenía). Visto en clase:
 *      página CV "Introducción a FreeRTOS", apartado 4.2 "Control de
 *      recursos compartidos", y usado en MI practica_freertos_ivan.ino (10)
 *    - reintento de la petición de token si no contestan
 *    - comprobación correcta de la WiFi
 *    - vTaskDelayUntil (periodo exacto)
 *    - por si acaso, acepta también otros nombres de campo ("temp_max",
 *      "t_max"...) e intervalos opcionales; si el examen es igual que el de
 *      Jose esto no estorba (usa "temp"/"hum" primero)
 *
 *  CÓMO LEER ESTE ARCHIVO
 *  - // [RESUMEN 2026] "..."   -> frase del RESUMEN de este año (lo que
 *                                 sé que cae, sin detalles).
 *  - // [ENUNCIADO 2025] "..." -> frase LITERAL del enunciado de Jose, que
 *                                 es el que se programa (topics, tiempos,
 *                                 formato del mensaje).
 *  - // >>> AJUSTAR            -> solo si el día del examen algo difiere
 *                                 del de Jose (si es igual: solo NOMBRE).
 *  - Lo demás: explicación de cada línea.
 *
 *  QUÉ HACE, EN ORDEN
 *   1. Tarea "MQTT": conecta WiFi y broker, se SUSCRIBE al topic de config y
 *      ENVÍA la petición de token {"nombre":...}. La repite cada 5 s hasta
 *      recibir respuesta. Mantiene la conexión (reconexión automática).
 *   2. Callback: al llegar {"token":..,"temp":..,"hum":..} guarda token y
 *      umbrales y abre el SEMÁFORO.
 *   3. Tarea "Sensor": espera al semáforo; luego cada 5 s lee el DHT11.
 *        - Si hay ALARMA (temp > umbral o hum > umbral) -> envía YA.
 *        - Si NO hay alarma -> envía solo cada 30 s.
 *      Mensaje: {"token","sensor":{"temp","hum"},"nombre","MAC","IP","alarma"}
 *
 *  ANTES DE SUBIR: Placa "ESP32C3 Dev Module" · Monitor serie 115200 ·
 *  si no sale nada: Herramientas -> USB CDC On Boot -> Enabled.
 *  Librerías: PubSubClient, ArduinoJson (v7), DHT sensor library for ESPx.
 *
 *  DHT11 (¡CONECTAR CON EL USB DESENCHUFADO!): VCC->3V3, GND->GND,
 *  DATA->GPIO 4. Si inviertes VCC/GND el sensor se calienta y se estropea.
 * ############################################################################
 */


// ============================================================================
//  1) LIBRERÍAS
// ============================================================================
#include <WiFi.h>          // WiFi del ESP32
#include <PubSubClient.h>  // cliente MQTT
#include "DHTesp.h"        // sensor DHT11

// [RESUMEN 2026] "Se recomienda utilizar la librería ArduinoJson para la
//                   creación y el parsing de los mensajes."
// [ENUNCIADO 2025] "Uso de JSON con los formatos especificados (recomendado
//                   usar librería ArduinoJson)"
#include <ArduinoJson.h>

// Macro del profesor: imprime [tarea - función():línea] delante de cada mensaje
#define DEBUG_STRING "["+String(pcTaskGetName(NULL))+" - "+String(__FUNCTION__)+"():"+String(__LINE__)+"] "


// ============================================================================
//  2) >>> AJUSTAR: TODO LO QUE CAMBIA SEGÚN EL ENUNCIADO ESTÁ AQUÍ
// ============================================================================

// --- Tu nombre (va en la petición de token y en cada mensaje) ---
// [ENUNCIADO 2025] el mensaje JSON: {"nombre":"<nombre del estudiante>"}
const String NOMBRE = "Ivan Perez";                    // >>> AJUSTAR

// --- Topics (la parte delante del hostname) ---
// El programa construye: PREFIJO + hostname, p.ej. "examen/token/esp32c3-D6E6CC"
// [ENUNCIADO 2025] "el ESP32 debe publicar en: examen/token/<HOSTNAME>"
const String PREFIJO_TOPIC_TOKEN  = "examen/token/";   // >>> AJUSTAR: aquí PUBLICAMOS la petición
// [ENUNCIADO 2025] "El ESP32 debe estar suscrito, antes de enviar el mensaje
//                   descrito anteriormente, al topic: examen/config/<HOSTNAME>"
const String PREFIJO_TOPIC_CONFIG = "examen/config/";  // >>> AJUSTAR: aquí RECIBIMOS token+umbrales
// [ENUNCIADO 2025] "Los mensajes deben publicarse en el topic: examen/envio/<HOSTNAME>"
const String PREFIJO_TOPIC_ENVIO  = "examen/envio/";   // >>> AJUSTAR: aquí PUBLICAMOS los datos
// Si el enunciado del día separa alarmas en otro topic, pon aquí su prefijo
// (si lo dejas igual que ENVIO, todo va al mismo topic, como el año pasado).
const String PREFIJO_TOPIC_ALARMA = "examen/envio/";   // >>> AJUSTAR si hay topic de alarma propio

// --- Nombres de los campos que llegan en la configuración ---
// [ENUNCIADO 2025] esperar un mensaje JSON con este formato:
//                  { "token": "ABCD1234568", "temp": 27, "hum": 70 }
// El profesor usa nombres distintos según la versión del examen (los he visto
// en el broker: "temp"/"temp_max"/"t_max" y "hum"/"hum_max"/"h_max").
// El programa prueba los tres; el de Jose ("temp"/"hum") va el primero.
const char* CAMPO_TOKEN   = "token";                                  // >>> AJUSTAR
const char* CAMPOS_TEMP[] = {"temp", "temp_max", "t_max"};            // >>> AJUSTAR
const char* CAMPOS_HUM[]  = {"hum",  "hum_max",  "h_max"};            // >>> AJUSTAR
// Algunas versiones mandan también los intervalos en segundos:
const char* CAMPOS_T_MUESTREO[] = {"sample_interval_s", "ts_muestreo", "muestreo"};   // >>> AJUSTAR
const char* CAMPOS_T_ENVIO[]    = {"periodic_interval_s", "ts_envio", "envio"};       // >>> AJUSTAR

// --- Tiempos (se sobreescriben si la configuración trae intervalos) ---
// [ENUNCIADO 2025] "Lea el DHT11 cada 5 segundos"
unsigned long periodo_muestreo_ms = 5000;              // >>> AJUSTAR
// [ENUNCIADO 2025] "Si NO hay alarma -> enviar cada 30 segundos"
unsigned long periodo_envio_ms    = 30000;             // >>> AJUSTAR
// Cada cuánto repetimos la petición de token si nadie contesta
#define REINTENTO_TOKEN_MS 5000

// --- Pin del sensor ---
#define DHT_PIN 4                                      // >>> AJUSTAR (4 ó 5)
#define LED_PIN 8                                      // LED RGB de la ESP32-C3


// ============================================================================
//  3) RED Y BROKER (los del laboratorio)
// ============================================================================
// [ENUNCIADO 2025] "Conectar a: SSID: infind  Password: 1518wifi"
const char* ssid     = "infind";
const char* password = "1518wifi";
// [ENUNCIADO 2025] "Servidor: iot.ac.uma.es  Puerto: 1883  usuario: infind
//                   contraseña: zancudo"
const char* mqtt_server = "iot.ac.uma.es";
const int   mqtt_port   = 1883;
const char* mqtt_user   = "infind";
const char* mqtt_pass   = "zancudo";


// ============================================================================
//  4) OBJETOS Y VARIABLES GLOBALES (las ven todas las funciones y tareas)
// ============================================================================
WiFiClient   wClient;               // conexión de red TCP
PubSubClient mqtt_client(wClient);  // cliente MQTT que usa esa conexión
DHTesp       dht;                   // objeto del sensor

String ID_PLACA;                    // hostname, p.ej. "esp32c3-D6E6CC"
String topic_token, topic_config, topic_envio, topic_alarma;

// Lo que nos manda el sistema en la configuración.
// "volatile": la cambia el callback (tarea MQTT) y la lee la tarea Sensor.
volatile bool autenticado = false;
String token = "";
float umbral_temp = 100.0;          // valores "imposibles" hasta recibir los reales
float umbral_hum  = 100.0;


// ============================================================================
//  5) FreeRTOS: PRIORIDADES, SEMÁFORO Y MUTEX
// ============================================================================
// Número más alto = más importante. El sensor por encima, para que lea y
// envíe justo a su hora (como en mi práctica de FreeRTOS, 10/10).
#define PRIO_MQTT   1
#define PRIO_SENSOR 2

// SEMÁFORO binario: la tarea Sensor espera en "rojo" hasta que llegue el token.
// [ENUNCIADO 2025] "Se pueden usar semáforos para sincronizar el comienzo del
//                   envío de datos"
SemaphoreHandle_t semConfigRecibida;

// MUTEX ("candado"): PubSubClient NO se puede usar desde dos tareas a la vez.
// Quien quiera usar mqtt_client coge el candado, lo usa y lo suelta.
// (Esto es lo que le faltaba al código de Jose.)
// Visto en la asignatura: CV "Introducción a FreeRTOS" 4.2 (xSemaphoreCreateMutex,
// xSemaphoreTake / xSemaphoreGive) y en tu practica_freertos_ivan.ino, mismo
// nombre mutexMqtt y mismo uso -> nota 10 "Todo correcto".
SemaphoreHandle_t mutexMqtt;


// ============================================================================
//  6) FUNCIÓN AUXILIAR: leer un número probando varios nombres de campo
//  Ejemplo: lee_numero(json, CAMPOS_TEMP, 3, umbral_temp)
//  Prueba "temp", luego "temp_max", luego "t_max". Si encuentra uno que sea
//  número, lo guarda en 'destino' y devuelve true. Si no, no toca 'destino'.
// ============================================================================
bool lee_numero(JsonDocument &json, const char* const campos[], int n, float &destino) {
  for (int i = 0; i < n; i++) {                 // recorrer la lista de nombres
    if (json[campos[i]].is<float>()) {          // ¿existe y es un número?
      destino = json[campos[i]].as<float>();    // guardarlo
      return true;
    }
  }
  return false;                                 // ninguno encontrado
}


// ============================================================================
//  7) CONEXIÓN WiFi
// ============================================================================
void conecta_wifi() {
  Serial.println(DEBUG_STRING + "Conectando a la WiFi " + String(ssid));
  WiFi.mode(WIFI_STA);                     // modo cliente
  WiFi.begin(ssid, password);              // iniciar conexión
  while (WiFi.status() != WL_CONNECTED) {  // esperar hasta conectar
    vTaskDelay(pdMS_TO_TICKS(200));
    Serial.print(".");
  }
  Serial.println();
  Serial.println(DEBUG_STRING + "WiFi OK. IP: " + WiFi.localIP().toString()
                 + "  MAC: " + WiFi.macAddress());
}


// ============================================================================
//  8) PETICIÓN DE TOKEN
// ============================================================================
// [RESUMEN 2026] "una autenticación por MQTT que se realizará enviando una
//                   clave a un topic"
// [ENUNCIADO 2025] "Una vez conectado al broker MQTT, el ESP32 debe publicar en:
//                   examen/token/<HOSTNAME> el mensaje JSON: {"nombre":"<nombre del estudiante>"}"
// (Se llama siempre con el mutex ya cogido por la tarea MQTT.)
void pide_token() {
  JsonDocument json;
  json["nombre"] = NOMBRE;                 // >>> AJUSTAR si piden "clave" u otro campo
  // json["clave"] = "XXXX";               //     (ejemplo si te dan una clave)
  String mensaje;
  serializeJson(json, mensaje);            // objeto -> texto {"nombre":"Ivan Perez"}
  bool ok = mqtt_client.publish(topic_token.c_str(), mensaje.c_str());
  Serial.println(DEBUG_STRING + (ok ? "Petición de token -> " : "ERROR petición -> ")
                 + topic_token + " " + mensaje);
}


// ============================================================================
//  9) CONEXIÓN MQTT (+ suscripción ANTES de pedir el token)
// ============================================================================
void conecta_mqtt() {
  while (!mqtt_client.connected()) {
    Serial.println(DEBUG_STRING + "Conectando a MQTT...");
    // ClientID = hostname: siempre el mismo para esta placa
    if (mqtt_client.connect(ID_PLACA.c_str(), mqtt_user, mqtt_pass)) {
      Serial.println(DEBUG_STRING + "Conectado al broker");

      // [ENUNCIADO 2025] "El ESP32 debe estar suscrito, antes de enviar el
      //                   mensaje descrito anteriormente, al topic: examen/config/<HOSTNAME>"
      // [RESUMEN 2026] "que recibirá la placa suscribiéndose al topic adecuado"
      mqtt_client.subscribe(topic_config.c_str());
      Serial.println(DEBUG_STRING + "Suscrito a " + topic_config);
      // (La petición de token la manda el bucle de taskMQTT, y la repite.)
    } else {
      // -2 = no llega al servidor · 4/5 = usuario o clave MQTT mal
      Serial.println(DEBUG_STRING + "Fallo rc=" + String(mqtt_client.state()) + ", reintento en 5 s");
      vTaskDelay(pdMS_TO_TICKS(5000));
    }
  }
}


// ============================================================================
//  10) CALLBACK: se ejecuta solo al llegar un mensaje (dentro de loop())
//  NO publicar aquí: la tarea MQTT ya tiene el mutex cogido.
// ============================================================================
void procesa_mensaje(char* topic, byte* payload, unsigned int length) {
  String mensaje = "";
  for (unsigned int i = 0; i < length; i++) mensaje += (char)payload[i];  // bytes -> texto
  Serial.println(DEBUG_STRING + "Recibido [" + String(topic) + "] " + mensaje);

  if (String(topic) != topic_config) return;   // solo nos interesa la configuración

  // [RESUMEN 2026] "nuestro sistema responderá enviando otro mensaje con un
  //                   token de autenticación y los umbrales máximos de los sensores"
  // [ENUNCIADO 2025] { "token": "ABCD1234568", "temp": 27, "hum": 70 }
  JsonDocument json;
  DeserializationError error = deserializeJson(json, mensaje);   // texto -> objeto
  if (error) {
    Serial.println(DEBUG_STRING + "JSON de configuración no válido: " + String(error.c_str()));
    return;
  }

  // TOKEN: "el token que debería incluirse como autenticación en todos los mensajes publicados"
  if (json[CAMPO_TOKEN].isNull()) {
    Serial.println(DEBUG_STRING + "La configuración no trae token");
    return;
  }
  token = json[CAMPO_TOKEN].as<String>();      // as<String> vale aunque venga como número

  // UMBRALES: "los humbrales de temperatura y humedad máximas"
  lee_numero(json, CAMPOS_TEMP, 3, umbral_temp);
  lee_numero(json, CAMPOS_HUM,  3, umbral_hum);

  // INTERVALOS (solo si vienen; en segundos -> los pasamos a milisegundos)
  float seg;
  if (lee_numero(json, CAMPOS_T_MUESTREO, 3, seg) && seg > 0) periodo_muestreo_ms = (unsigned long)(seg * 1000);
  if (lee_numero(json, CAMPOS_T_ENVIO,    3, seg) && seg > 0) periodo_envio_ms    = (unsigned long)(seg * 1000);

  Serial.println(DEBUG_STRING + "Token=" + token + "  umbral_temp=" + String(umbral_temp)
                 + "  umbral_hum=" + String(umbral_hum) + "  muestreo=" + String(periodo_muestreo_ms)
                 + " ms  envio=" + String(periodo_envio_ms) + " ms");

  // Primera vez: abrir el semáforo para que empiece la tarea Sensor.
  // (Si llega otra configuración después, solo se actualizan los valores.)
  if (!autenticado) {
    autenticado = true;
    xSemaphoreGive(semConfigRecibida);
  }
}


// ============================================================================
//  11) TAREA 1: CONEXIÓN WiFi/MQTT
// ============================================================================
// [ENUNCIADO 2025] "1. Conexión WiFi y MQTT (obligatorio en una tarea
//                   independiente FreeRTOS)" · "La tarea debe mantener la
//                   reconexión automática en caso de fallo."
void taskMQTT(void *pvParameters) {
  conecta_wifi();

  // [RESUMEN 2026] "En los topics que se usen para publicar y para recibir
  //                   información se utilizará el identificador de la placa
  //                   obtenido con WiFi.getHostname()."
  // [ENUNCIADO 2025] "Uso obligatorio de WiFi.getHostname() para generar los topics"
  ID_PLACA     = String(WiFi.getHostname());
  topic_token  = PREFIJO_TOPIC_TOKEN  + ID_PLACA;
  topic_config = PREFIJO_TOPIC_CONFIG + ID_PLACA;
  topic_envio  = PREFIJO_TOPIC_ENVIO  + ID_PLACA;
  topic_alarma = PREFIJO_TOPIC_ALARMA + ID_PLACA;
  Serial.println(DEBUG_STRING + "Hostname     : " + ID_PLACA);
  Serial.println(DEBUG_STRING + "Topic token  : " + topic_token);
  Serial.println(DEBUG_STRING + "Topic config : " + topic_config);
  Serial.println(DEBUG_STRING + "Topic envío  : " + topic_envio);
  Serial.println(DEBUG_STRING + "Topic alarma : " + topic_alarma);

  mqtt_client.setServer(mqtt_server, mqtt_port);
  mqtt_client.setBufferSize(1024);           // mensajes largos
  mqtt_client.setCallback(procesa_mensaje);  // función a llamar al recibir

  unsigned long ultima_peticion = 0;

  while (true) {
    xSemaphoreTake(mutexMqtt, portMAX_DELAY);          // coger el candado

    // Reconexión automática (Jose comprobaba MQTT donde debía comprobar WiFi)
    if (WiFi.status() != WL_CONNECTED) conecta_wifi();
    if (!mqtt_client.connected())      conecta_mqtt();

    // Pedir el token hasta que llegue (la primera vez inmediatamente)
    if (!autenticado && (ultima_peticion == 0 || millis() - ultima_peticion >= REINTENTO_TOKEN_MS)) {
      ultima_peticion = millis();
      pide_token();
    }

    mqtt_client.loop();                                // recibir mensajes / mantener conexión
    xSemaphoreGive(mutexMqtt);                         // soltar el candado
    vTaskDelay(pdMS_TO_TICKS(10));                     // dejar CPU a otras tareas
  }
}


// ============================================================================
//  12) PUBLICAR CON CANDADO (lo usa la tarea Sensor)
// ============================================================================
bool publica(const String &topic, const String &mensaje) {
  bool ok = false;
  if (xSemaphoreTake(mutexMqtt, pdMS_TO_TICKS(1000)) == pdTRUE) {   // esperar candado máx. 1 s
    ok = mqtt_client.publish(topic.c_str(), mensaje.c_str());
    xSemaphoreGive(mutexMqtt);
  }
  Serial.println(DEBUG_STRING + (ok ? "Publicado " : "ERROR publicando ") + topic + " " + mensaje);
  return ok;
}


// ============================================================================
//  13) CREAR EL MENSAJE DE DATOS (mismo formato siempre)
// ============================================================================
// [ENUNCIADO 2025] Formato de envío JSON requerido:
//   { "token": "<token recibido>", "sensor": { "temp": <valor>, "hum": <valor> },
//     "nombre": "<nombre del estudiante>", "MAC": "<macAddress>",
//     "IP": "<ipAddress>", "alarma": true/false }
// [RESUMEN 2026] "En los mensajes enviados por MQTT, debes incluir los siguientes datos:"
String crea_mensaje(float temp, float hum, bool alarma) {
  JsonDocument json;
  json["token"] = token;                          // "Información de autenticación (token)."
  json["sensor"]["temp"] = temp;                  // "Valores leídos del sensor (temperatura y humedad)."
  json["sensor"]["hum"]  = hum;                   //   -> objeto anidado "sensor"
  json["nombre"] = NOMBRE;
  json["MAC"] = WiFi.macAddress();                // "Dirección MAC e IP de la placa ESP32
  json["IP"]  = WiFi.localIP().toString();        //  (usando WiFi.localIP() y WiFi.macAddress())."
  json["alarma"] = alarma;                        // "Estado normal/alarma de los sensores" (true/false)
  // >>> AJUSTAR: si piden "estado":"normal"/"alarma" en texto, añade:
  // json["estado"] = alarma ? "alarma" : "normal";
  String mensaje;
  serializeJson(json, mensaje);
  return mensaje;
}


// ============================================================================
//  14) TAREA 2: SENSOR + ENVÍOS
// ============================================================================
// [RESUMEN 2026] "programar la placa ESP32 utilizando FreeRTOS para leer
//                   periódicamente los valores de un sensor DHT11"
// [ENUNCIADO 2025] "Debe implementarse una tarea o temporizador FreeRTOS que:
//                   Lea el DHT11 cada 5 segundos"
void taskSensor(void *pvParameters) {

  // [ENUNCIADO 2025] "Hasta recibir este mensaje, el sistema no debe publicar datos."
  // [RESUMEN 2026] "Previamente al arranque de los envíos periódicos será
  //                   necesario realizar una autenticación"
  Serial.println(DEBUG_STRING + "Esperando configuración (token y umbrales)...");
  xSemaphoreTake(semConfigRecibida, portMAX_DELAY);
  Serial.println(DEBUG_STRING + "Configuración recibida: empiezo a medir");

  TickType_t ultimo_despertar = xTaskGetTickCount();  // referencia para periodo exacto
  unsigned long ultimo_envio = millis();              // cuándo se envió el último mensaje
  // (así el primer envío normal sale a los 30 s; si hay alarma, sale ya)

  while (true) {
    // ---- LEER ----
    TempAndHumidity lectura = dht.getTempAndHumidity();   // temp y hum en una sola lectura

    if (dht.getStatus() != DHTesp::ERROR_NONE) {
      Serial.println(DEBUG_STRING + "Fallo DHT11: " + String(dht.getStatusString()));
    } else {
      float temp = lectura.temperature;
      float hum  = lectura.humidity;

      // ---- COMPROBAR ALARMA ----
      // [ENUNCIADO 2025] "Compruebe si: (temperatura > umbral_temperatura) ó (humedad > umbral_humedad)"
      // [RESUMEN 2026] "Mensajes de alarma: Se enviarán cuando los valores del
      //                   sensor superen los umbrales máximos de temperatura y humedad."
      bool alarma = (temp > umbral_temp) || (hum > umbral_hum);

      Serial.println(DEBUG_STRING + "T=" + String(temp, 1) + " H=" + String(hum, 1)
                     + (alarma ? "  -> ALARMA" : "  -> normal"));

      // ---- DECIDIR SI SE ENVÍA ----
      // [ENUNCIADO 2025] "Si hay alarma en el momento de la lectura del sensor
      //                   (cada 5 segundos) -> enviar inmediatamente."
      // [ENUNCIADO 2025] "Si NO hay alarma -> enviar cada 30 segundos"
      // [ENUNCIADO 2025] "En el caso de que la situación de alarma se prolongue,
      //                   se seguirían enviando mensajes cada 5 segundos"
      // [RESUMEN 2026] "Mensajes periódicos: Indicarán el estado normal de los
      //                   sensores con los valores de temperatura y humedad."
      bool toca_periodico = (millis() - ultimo_envio >= periodo_envio_ms);

      if (alarma || toca_periodico) {
        // [ENUNCIADO 2025] "El mensaje a enviar siempre tiene el mismo formato,
        //                   sólo cambia el campo "alarma""
        String mensaje = crea_mensaje(temp, hum, alarma);
        publica(alarma ? topic_alarma : topic_envio, mensaje);
        ultimo_envio = millis();                      // reinicia la cuenta de 30 s
      }

      // LED: rojo = alarma, verde = normal
      if (alarma) neopixelWrite(LED_PIN, 40, 0, 0);
      else        neopixelWrite(LED_PIN, 0, 20, 0);
    }

    // ---- ESPERAR EXACTAMENTE EL PERIODO DE MUESTREO (5 s) ----
    // vTaskDelayUntil no acumula retraso (Jose usaba vTaskDelay).
    vTaskDelayUntil(&ultimo_despertar, pdMS_TO_TICKS(periodo_muestreo_ms));
  }
}


// ============================================================================
//  15) SETUP / LOOP
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  neopixelWrite(LED_PIN, 0, 0, 0);               // LED apagado

  dht.setup(DHT_PIN, DHTesp::DHT11);             // pin y tipo de sensor

  semConfigRecibida = xSemaphoreCreateBinary();  // semáforo (empieza en rojo)
  mutexMqtt         = xSemaphoreCreateMutex();   // candado (empieza libre)

  // [ENUNCIADO 2025] "Uso de elementos FreeRTOS, como mínimo: Tarea para
  //                   gestionar la conexión WiFi/MQTT con reconexión automática ·
  //                   Tarea o temporizador para medición del sensor y envíos periódicos"
  xTaskCreate(taskMQTT,   "MQTT",   6144, NULL, PRIO_MQTT,   NULL);
  xTaskCreate(taskSensor, "Sensor", 6144, NULL, PRIO_SENSOR, NULL);

  Serial.println(DEBUG_STRING + "Tareas creadas");
  vTaskDelete(NULL);                             // loop() no se ejecutará
}

void loop() {
  // vacío: todo lo hacen las tareas
}


/*
 * ############################################################################
 *  PROBARLO EN CASA (sin el sistema del profesor) con Node-RED
 * ############################################################################
 *  1. Sube el programa; en el monitor serie copia el hostname (esp32c3-XXXXXX).
 *  2. Node-RED:
 *       [mqtt in: examen/token/esp32c3-XXXXXX] -> [debug]   (ves tu petición)
 *       [inject: payload JSON {"token":"PRUEBA123","temp":20,"hum":80}]
 *          -> [mqtt out: examen/config/esp32c3-XXXXXX]
 *       [mqtt in: examen/envio/esp32c3-XXXXXX] -> [debug]   (ves tus datos)
 *  3. Pulsa el inject: en el monitor serie sale "Token=PRUEBA123" y empiezan
 *     los envíos (cada 30 s si es normal).
 *  4. Para ver la ALARMA: inyecta "temp" por debajo de la temperatura actual
 *     (p.ej. 10) -> mensajes cada 5 s con "alarma":true.
 *
 *  OJO: el sistema del profesor deja la configuración RETENIDA en el broker.
 *  Si reinicias la placa, la recibe nada más suscribirse (no pasa nada).
 *
 *  CHECKLIST CON EL ENUNCIADO DEL DÍA (busca ">>> AJUSTAR")
 *   [ ] NOMBRE y campo de la petición ("nombre", "clave"...)
 *   [ ] 4 prefijos de topic (¿hay topic de alarma separado?)
 *   [ ] nombres de token / umbrales / intervalos en la configuración
 *   [ ] periodo de muestreo y de envío
 *   [ ] formato del mensaje en crea_mensaje() (¿"estado" en texto? ¿otros nombres?)
 *   [ ] DHT_PIN
 * ############################################################################
 */
