/*
 * ############################################################################
 *  EXAMEN DE MÍNIMOS - EJERCICIO 2  (versión EXPLICADA línea a línea)
 *  "programación ESP32 - Sensor DHT11 y MQTT con FreeRTOS"
 * ############################################################################
 *
 *  CÓMO LEER ESTE ARCHIVO
 *  ----------------------
 *  - Las líneas que empiezan por   // [ENUNCIADO] "..."   copian una frase LITERAL
 *    del enunciado. Justo debajo está el código que la resuelve.
 *  - Las líneas   // >>> AJUSTAR   marcan lo que tendrás que cambiar el día del
 *    examen con los datos que te den (clave, topics, nombres de campos...).
 *  - Todo lo demás son explicaciones para entender qué hace cada línea.
 *
 *  IDEA GENERAL DEL PROGRAMA (en 6 pasos)
 *  --------------------------------------
 *   1. Conectar la placa a la WiFi del laboratorio.
 *   2. Conectar con el "broker" MQTT (el servidor de mensajes iot.ac.uma.es).
 *   3. AUTENTICARSE: mandar una clave y esperar la respuesta con un token
 *      (una "contraseña temporal") y los umbrales máximos.
 *   4. Cuando ya tenemos token, cada 30 s leer el sensor DHT11.
 *   5. Publicar siempre un mensaje PERIÓDICO (estado normal o alarma).
 *   6. Si la temperatura o la humedad superan su umbral, publicar ADEMÁS un
 *      mensaje de ALARMA.
 *  Todo esto repartido en 2 TAREAS de FreeRTOS que se ejecutan "a la vez".
 *
 *  ANTES DE SUBIR EL PROGRAMA
 *  --------------------------
 *  - Arduino IDE -> Herramientas -> Placa -> "ESP32C3 Dev Module".
 *  - Herramientas -> Puerto -> el COM de la placa.
 *  - Si el monitor serie no muestra nada: Herramientas -> USB CDC On Boot -> Enabled.
 *  - Librerías (Herramientas -> Gestionar librerías):
 *        PubSubClient  ·  ArduinoJson (versión 7)  ·  DHT sensor library for ESPx
 *  - Monitor serie a 115200 baudios.
 *
 *  CONEXIÓN DEL DHT11  (¡HAZLA CON EL USB DESCONECTADO!)
 *  -----------------------------------------------------
 *     DHT11 VCC  -> pin 3V3 de la placa
 *     DHT11 GND  -> pin GND de la placa
 *     DHT11 DATA -> GPIO 4 (o el que digan; en el ejemplo ESP-NOW era el 5)
 *  ¡Cuidado! Si inviertes VCC y GND el sensor se calienta y se estropea.
 * ############################################################################
 */


// ============================================================================
//  1) LIBRERÍAS
//  Un #include "pega" aquí el código de una librería para poder usar sus
//  funciones. Sin ellas el compilador no sabría qué es WiFi, MQTT o DHT.
// ============================================================================
#include <WiFi.h>          // Conexión WiFi del ESP32 (WiFi.begin, WiFi.localIP...)
#include <PubSubClient.h>  // Cliente MQTT: conectar, publicar y suscribirse

// [ENUNCIADO] "Se recomienda utilizar la librería ArduinoJson para la creación
//              y el parsing de los mensajes."
#include <ArduinoJson.h>   // Crear (serializar) y leer (deserializar/parsear) JSON

#include "DHTesp.h"        // Leer el sensor DHT11 (librería "DHT sensor library for ESPx")


// ============================================================================
//  2) MACRO DE DEPURACIÓN (copiada del repositorio del profesor)
//  Un #define es un "copiar y pegar" automático: cada vez que escribas
//  DEBUG_STRING, el compilador lo cambia por todo lo que hay a la derecha.
//  Resultado en el monitor serie:  [NombreTarea - nombreFuncion():linea]
//  Así ves QUÉ tarea y QUÉ función imprimió cada mensaje.
// ============================================================================
#define DEBUG_STRING "["+String(pcTaskGetName(NULL))+" - "+String(__FUNCTION__)+"():"+String(__LINE__)+"] "


// ============================================================================
//  3) DATOS QUE PUEDES TENER QUE CAMBIAR EN EL EXAMEN
// ============================================================================

// Pin (GPIO) donde está conectado el cable DATA del DHT11.
#define DHT_PIN 4            // >>> AJUSTAR si tu sensor está en otro pin (p.ej. 5)

// LED RGB que lleva la propia placa ESP32-C3 (está en el GPIO 8).
// Lo usaremos para ver de un vistazo: verde = normal, rojo = alarma.
#define LED_PIN 8

// [ENUNCIADO] "enviando una clave a un topic"
// La clave te la dará el profesor en el enunciado.
const char* CLAVE = "PON_AQUI_LA_CLAVE";   // >>> AJUSTAR

// Cada cuánto tiempo leemos y enviamos (en milisegundos: 30000 ms = 30 s).
// [ENUNCIADO] "leer periódicamente los valores de un sensor DHT11"
#define PERIODO_ENVIO_MS 30000              // >>> AJUSTAR si piden otro periodo

// Cada cuánto repetimos la petición de autenticación si nadie contesta.
#define PERIODO_REINTENTO_AUTH_MS 5000

// Umbrales máximos. Empiezan con un valor "de seguridad", pero se
// SOBREESCRIBEN con los que nos mande el sistema en la autenticación.
// [ENUNCIADO] "nuestro sistema responderá enviando otro mensaje con un token
//              de autenticación y los umbrales máximos de los sensores"
float umbral_temp = 30.0;   // ºC
float umbral_hum  = 70.0;   // %


// ============================================================================
//  4) DATOS DE LA RED Y DEL BROKER MQTT (los del laboratorio, no cambian)
// ============================================================================
const String ssid        = "infind";         // nombre de la WiFi
const String password    = "1518wifi";       // contraseña de la WiFi
const String mqtt_server = "iot.ac.uma.es";  // dirección del broker MQTT
const String mqtt_user   = "infind";         // usuario del broker
const String mqtt_pass   = "zancudo";        // contraseña del broker
// OJO: con el usuario "infind" TODOS los topics deben empezar por "infind/".


// ============================================================================
//  5) OBJETOS GLOBALES
//  "Global" = declarado fuera de cualquier función, así lo pueden usar todas.
// ============================================================================
WiFiClient   wClient;               // la "tubería" de red (TCP) por WiFi
PubSubClient mqtt_client(wClient);  // el cliente MQTT, que usa esa tubería
DHTesp       dht;                   // el objeto que habla con el sensor DHT11

// Identificador de la placa y nombres de los topics. Se rellenan cuando ya
// hay WiFi, porque el hostname lo asigna la WiFi (ver conecta_wifi()).
String ID_PLACA;
String topic_clave;       // donde PUBLICAMOS la clave
String topic_respuesta;   // donde nos SUSCRIBIMOS para recibir token+umbrales
String topic_datos;       // donde publicamos los mensajes periódicos
String topic_alarma;      // donde publicamos los mensajes de alarma

// Estado de la autenticación.
// "volatile" avisa al compilador de que esta variable la cambia otra tarea
// (el callback MQTT), así que debe leerla siempre de memoria.
volatile bool autenticado = false;
String token = "";        // aquí guardaremos el token recibido


// ============================================================================
//  6) HERRAMIENTAS DE FreeRTOS
//  FreeRTOS es el "sistema operativo" pequeño del ESP32: permite tener varias
//  TAREAS (como varios loop() independientes) que se reparten la CPU.
// ============================================================================

// Prioridades: número MÁS ALTO = tarea MÁS IMPORTANTE (se ejecuta antes).
// La tarea del sensor es más prioritaria para que, cuando toque leer,
// lo haga sin esperar (igual que en la práctica de FreeRTOS).
#define PRIO_MQTT   1
#define PRIO_SENSOR 2

// SEMÁFORO BINARIO = un "semáforo de tráfico" entre tareas.
// La tarea del sensor se queda parada en rojo hasta que la tarea MQTT lo
// pone en verde (cuando ya estamos autenticados).
SemaphoreHandle_t semAutenticado;

// MUTEX = un "candado". El cliente MQTT no se puede usar desde dos tareas a
// la vez; quien quiera usarlo coge el candado, lo usa y lo suelta.
SemaphoreHandle_t mutexMqtt;


// ============================================================================
//  7) FUNCIÓN: CONECTAR A LA WiFi
// ============================================================================
void conecta_wifi() {
  Serial.println(DEBUG_STRING + "Conectando a la WiFi " + ssid);
  WiFi.mode(WIFI_STA);                    // modo "estación": nos conectamos a un router
  WiFi.begin(ssid, password);             // empezamos la conexión
  while (WiFi.status() != WL_CONNECTED) { // mientras NO esté conectada...
    vTaskDelay(pdMS_TO_TICKS(100));       // ...esperamos 100 ms (versión FreeRTOS de delay)
    Serial.print(".");                    // y pintamos un punto para ver que va avanzando
  }
  Serial.println();

  // [ENUNCIADO] "Dirección MAC e IP de la placa ESP32 (usando WiFi.localIP()
  //              y WiFi.macAddress())"
  // Las imprimimos ya para comprobarlas; luego irán en todos los mensajes.
  Serial.println(DEBUG_STRING + "WiFi conectada. IP: " + WiFi.localIP().toString()
                 + "  MAC: " + WiFi.macAddress());
}


// ============================================================================
//  8) FUNCIÓN: CONECTAR AL BROKER MQTT
// ============================================================================
void conecta_mqtt() {
  while (!mqtt_client.connected()) {      // repetir hasta conseguir conectar
    Serial.println(DEBUG_STRING + "Intentando conexión MQTT...");

    // connect(identificador, usuario, contraseña)
    // Usamos ID_PLACA como identificador: SIEMPRE el mismo para esta placa
    // (si fuese aleatorio el broker pensaría que somos otro dispositivo).
    if (mqtt_client.connect(ID_PLACA.c_str(), mqtt_user.c_str(), mqtt_pass.c_str())) {
      Serial.println(DEBUG_STRING + "Conectado al broker " + mqtt_server);

      // [ENUNCIADO] "los umbrales máximos de los sensores que recibirá la
      //              placa suscribiéndose al topic adecuado"
      // Nos suscribimos al topic de respuesta. ¡IMPORTANTE hacerlo ANTES de
      // enviar la clave! Si no, la respuesta podría llegar y perderse.
      mqtt_client.subscribe(topic_respuesta.c_str());
      Serial.println(DEBUG_STRING + "Suscrito a " + topic_respuesta);
    } else {
      // state() devuelve un código de error: -2 = no llega al servidor,
      // 4 o 5 = usuario/contraseña MQTT incorrectos.
      Serial.println(DEBUG_STRING + "ERROR " + String(mqtt_client.state()) + ", reintento en 5 s");
      vTaskDelay(pdMS_TO_TICKS(5000));
    }
  }
}


// ============================================================================
//  9) FUNCIÓN: ENVIAR LA CLAVE (petición de autenticación)
// ============================================================================
// [ENUNCIADO] "Previamente al arranque de los envíos periódicos será necesario
//              realizar una autenticación por MQTT que se realizará enviando
//              una clave a un topic"
// [ENUNCIADO] "Todo el intercambio de datos debe ser en formato JSON."
void envia_clave() {
  JsonDocument json;       // "documento" JSON vacío (es como un objeto {} )
  String mensaje;          // aquí quedará el JSON convertido a texto

  json["clave"] = CLAVE;                        // >>> AJUSTAR nombre del campo si lo dicen
  json["id"]    = ID_PLACA;                     // quién somos (opcional, ayuda)
  json["mac"]   = WiFi.macAddress();            // (opcional)
  json["ip"]    = WiFi.localIP().toString();    // (opcional)
  // Resultado: {"clave":"XXXX","id":"esp32c3-D6E6CC","mac":"58:CF:...","ip":"192.168..."}

  serializeJson(json, mensaje);   // SERIALIZAR = convertir el objeto JSON en texto

  // publish(topic, texto). Hay que pasar los String como texto de C con c_str().
  bool ok = mqtt_client.publish(topic_clave.c_str(), mensaje.c_str());
  Serial.println(DEBUG_STRING + (ok ? "Clave enviada a " : "ERROR enviando clave a ")
                 + topic_clave + " -> " + mensaje);
}


// ============================================================================
//  10) FUNCIÓN "CALLBACK": SE EJECUTA SOLA CUANDO LLEGA UN MENSAJE MQTT
//  La librería la llama automáticamente dentro de mqtt_client.loop().
//  Recibe: el topic, el contenido (payload) como bytes y su longitud.
//  NOTA: aquí NO publicamos nada (la tarea MQTT tiene el candado cogido).
// ============================================================================
void procesa_mensaje(char* topic, byte* payload, unsigned int length) {

  // Convertimos los bytes recibidos en un String para poder trabajar con él
  String mensaje = "";
  for (unsigned int i = 0; i < length; i++) {
    mensaje += (char)payload[i];          // añadimos cada byte como letra
  }
  Serial.println(DEBUG_STRING + "Mensaje recibido [" + String(topic) + "] " + mensaje);

  // ¿Es la respuesta a nuestra autenticación?
  if (String(topic) == topic_respuesta) {

    // [ENUNCIADO] "nuestro sistema responderá enviando otro mensaje con un
    //              token de autenticación y los umbrales máximos de los sensores"
    // Ejemplo de lo que puede llegar (los nombres pueden variar):
    //    {"token":"abc123","umbral_temp":28,"umbral_hum":60}

    JsonDocument json;
    // DESERIALIZAR / PARSEAR = convertir el texto en un objeto JSON
    DeserializationError error = deserializeJson(json, mensaje);
    if (error) {                                   // si el texto no es un JSON válido...
      Serial.println(DEBUG_STRING + "JSON no válido: " + String(error.c_str()));
      return;                                      // ...salimos sin hacer nada
    }

    // ---- TOKEN ----
    // .isNull() es "no existe ese campo". as<String>() lo convierte a texto
    // (sirve aunque el token venga como número).
    if (!json["token"].isNull()) {                 // >>> AJUSTAR nombre "token"
      token = json["token"].as<String>();
    }

    // ---- UMBRALES ----
    // json["x"] | valor  significa: "dame json["x"]; si no existe, usa valor".
    // Así, si no llega el umbral, se queda con el que ya teníamos.
    umbral_temp = json["umbral_temp"] | umbral_temp;   // >>> AJUSTAR nombre
    umbral_hum  = json["umbral_hum"]  | umbral_hum;    // >>> AJUSTAR nombre

    // Por si vienen anidados, p.ej. {"token":"..","umbrales":{"temperatura":28,"humedad":60}}
    if (json["umbrales"].is<JsonObject>()) {           // >>> AJUSTAR nombres
      umbral_temp = json["umbrales"]["temperatura"] | umbral_temp;
      umbral_hum  = json["umbrales"]["humedad"]     | umbral_hum;
    }

    Serial.println(DEBUG_STRING + "Token: '" + token + "'  umbral_temp=" + String(umbral_temp)
                   + "  umbral_hum=" + String(umbral_hum));

    // Si ya tenemos token y aún no estábamos autenticados...
    if (token.length() > 0 && !autenticado) {
      autenticado = true;                 // ...lo apuntamos (deja de pedir la clave)
      xSemaphoreGive(semAutenticado);     // ...y ponemos el SEMÁFORO EN VERDE:
                                          //    la tarea del sensor puede empezar
      Serial.println(DEBUG_STRING + "AUTENTICADO. Empiezan los envíos periódicos.");
    }
  }
}


// ============================================================================
//  11) TAREA 1 DE FreeRTOS: "MQTT Service"
//  Se encarga de: WiFi + broker + autenticación + mantener viva la conexión.
//  Una tarea es una función con un bucle infinito while(true) que nunca acaba.
//  "void *pvParameters" es un parámetro obligatorio de las tareas (no lo usamos).
// ============================================================================
void taskMQTTService(void *pvParameters) {

  conecta_wifi();   // paso 1: WiFi

  // [ENUNCIADO] "En los topics que se usen para publicar y para recibir
  //              información se utilizará el identificador de la placa
  //              obtenido con WiFi.getHostname()."
  ID_PLACA = String(WiFi.getHostname());   // p.ej. "esp32c3-D6E6CC"

  // Construimos los topics: "infind/" + id de placa + "/algo"
  topic_clave     = "infind/" + ID_PLACA + "/auth";            // >>> AJUSTAR
  topic_respuesta = "infind/" + ID_PLACA + "/auth/respuesta";  // >>> AJUSTAR
  topic_datos     = "infind/" + ID_PLACA + "/datos";           // >>> AJUSTAR
  topic_alarma    = "infind/" + ID_PLACA + "/alarma";          // >>> AJUSTAR

  Serial.println(DEBUG_STRING + "ID placa        : " + ID_PLACA);
  Serial.println(DEBUG_STRING + "Topic clave     : " + topic_clave);
  Serial.println(DEBUG_STRING + "Topic respuesta : " + topic_respuesta);
  Serial.println(DEBUG_STRING + "Topic datos     : " + topic_datos);
  Serial.println(DEBUG_STRING + "Topic alarma    : " + topic_alarma);

  // Configuración del cliente MQTT
  mqtt_client.setServer(mqtt_server.c_str(), 1883);  // servidor y puerto (1883 = MQTT normal)
  mqtt_client.setBufferSize(512);         // permite mensajes largos (por defecto solo 256 bytes)
  mqtt_client.setCallback(procesa_mensaje);  // qué función llamar al recibir un mensaje

  conecta_mqtt();   // paso 2: broker (y suscripción al topic de respuesta)

  unsigned long ultimo_envio_clave = 0;   // para saber cuándo reintentar la clave

  // ---- Bucle infinito de la tarea ----
  while (true) {
    xSemaphoreTake(mutexMqtt, portMAX_DELAY);   // coger el CANDADO del cliente MQTT
                                                // (portMAX_DELAY = esperar lo que haga falta)

    if (WiFi.status() != WL_CONNECTED) conecta_wifi();   // si se cayó la WiFi, reconectar
    if (!mqtt_client.connected())      conecta_mqtt();   // si se cayó MQTT, reconectar

    // Paso 3: mientras NO estemos autenticados, mandar la clave cada 5 s
    // millis() = milisegundos desde que arrancó la placa
    if (!autenticado &&
        (ultimo_envio_clave == 0 || millis() - ultimo_envio_clave >= PERIODO_REINTENTO_AUTH_MS)) {
      ultimo_envio_clave = millis();
      envia_clave();
    }

    // loop() es OBLIGATORIO: mantiene la conexión y es donde se reciben los
    // mensajes (aquí dentro se llama a procesa_mensaje()).
    mqtt_client.loop();

    xSemaphoreGive(mutexMqtt);          // soltar el CANDADO
    vTaskDelay(pdMS_TO_TICKS(10));      // descansar 10 ms para dejar CPU a otras tareas
  }
}


// ============================================================================
//  12) FUNCIÓN AUXILIAR: PUBLICAR UN MENSAJE CON EL CANDADO
//  La usa la tarea del sensor (que es otra tarea distinta a la de MQTT).
// ============================================================================
bool publica(const String &topic, const String &mensaje) {
  bool ok = false;
  // Intentamos coger el candado como mucho durante 1 s
  if (xSemaphoreTake(mutexMqtt, pdMS_TO_TICKS(1000)) == pdTRUE) {
    ok = mqtt_client.publish(topic.c_str(), mensaje.c_str());
    xSemaphoreGive(mutexMqtt);          // soltarlo SIEMPRE después de usarlo
  }
  Serial.println(DEBUG_STRING + (ok ? "Publicado " : "ERROR al publicar ") + topic + " -> " + mensaje);
  return ok;
}


// ============================================================================
//  13) TAREA 2 DE FreeRTOS: "Sensor"
//  Espera a la autenticación y después lee y publica cada 30 s.
// ============================================================================
// [ENUNCIADO] "deberás programar la placa ESP32 utilizando FreeRTOS para leer
//              periódicamente los valores de un sensor DHT11 (temperatura y humedad)"
void taskSensor(void *pvParameters) {

  // [ENUNCIADO] "Previamente al arranque de los envíos periódicos será
  //              necesario realizar una autenticación"
  // Esperamos en el SEMÁFORO hasta que procesa_mensaje() lo ponga en verde.
  Serial.println(DEBUG_STRING + "Esperando autenticación...");
  xSemaphoreTake(semAutenticado, portMAX_DELAY);
  Serial.println(DEBUG_STRING + "Semáforo superado: empiezo a leer el sensor");

  // Preparamos la temporización exacta:
  const TickType_t periodo = pdMS_TO_TICKS(PERIODO_ENVIO_MS); // 30 s pasados a "ticks"
  TickType_t ultimo_despertar = xTaskGetTickCount();          // "hora" actual en ticks

  // ---- Bucle infinito de la tarea ----
  while (true) {

    // ---- LEER EL SENSOR ----
    // [ENUNCIADO] "Valores leídos del sensor (temperatura y humedad)."
    TempAndHumidity lectura = dht.getTempAndHumidity();  // lee las dos cosas a la vez
    float temperatura = lectura.temperature;
    float humedad     = lectura.humidity;

    if (dht.getStatus() != DHTesp::ERROR_NONE) {
      // Lectura fallida (cable suelto, pin equivocado...). No enviamos datos falsos.
      Serial.println(DEBUG_STRING + "Error leyendo DHT11: " + String(dht.getStatusString()));
    } else {

      // ---- ¿HAY ALARMA? ----
      // [ENUNCIADO] "Mensajes de alarma: Se enviarán cuando los valores del
      //              sensor superen los umbrales máximos de temperatura y humedad."
      bool alarma_temp = temperatura > umbral_temp;   // true si supera el máximo
      bool alarma_hum  = humedad     > umbral_hum;
      bool hay_alarma  = alarma_temp || alarma_hum;   // || = "o": basta con uno

      // [ENUNCIADO] "Estado normal/alarma de los sensores"
      String estado = hay_alarma ? "alarma" : "normal";  // (condición ? si_true : si_false)

      // ---- MENSAJE PERIÓDICO ----
      // [ENUNCIADO] "Mensajes periódicos: Indicarán el estado normal de los
      //              sensores con los valores de temperatura y humedad."
      // [ENUNCIADO] "En los mensajes enviados por MQTT, debes incluir los
      //              siguientes datos:" -> token, temperatura, humedad, MAC, IP, estado
      JsonDocument json;
      json["token"]       = token;                        // "Información de autenticación (token)"
      json["temperatura"] = temperatura;                  // "Valores leídos del sensor"
      json["humedad"]     = humedad;
      json["mac"]         = WiFi.macAddress();            // "Dirección MAC ... WiFi.macAddress()"
      json["ip"]          = WiFi.localIP().toString();    // "... e IP ... WiFi.localIP()"
      json["estado"]      = estado;                       // "Estado normal/alarma"
      // Resultado: {"token":"abc","temperatura":24,"humedad":45,"mac":"..","ip":"..","estado":"normal"}

      String mensaje;
      serializeJson(json, mensaje);         // objeto JSON -> texto
      publica(topic_datos, mensaje);        // enviar por MQTT

      // ---- MENSAJE DE ALARMA (solo si se supera algún umbral) ----
      if (hay_alarma) {
        JsonDocument jalarma;
        jalarma["token"]       = token;
        jalarma["temperatura"] = temperatura;
        jalarma["humedad"]     = humedad;
        jalarma["mac"]         = WiFi.macAddress();
        jalarma["ip"]          = WiFi.localIP().toString();
        jalarma["estado"]      = "alarma";
        // Información extra útil: qué sensor ha saltado y con qué umbral
        jalarma["alarma_temperatura"] = alarma_temp;
        jalarma["alarma_humedad"]     = alarma_hum;
        jalarma["umbral_temp"]        = umbral_temp;
        jalarma["umbral_hum"]         = umbral_hum;

        String mensaje_alarma;
        serializeJson(jalarma, mensaje_alarma);
        publica(topic_alarma, mensaje_alarma);

        neopixelWrite(LED_PIN, 40, 0, 0);   // LED en ROJO (R=40, G=0, B=0)
      } else {
        neopixelWrite(LED_PIN, 0, 20, 0);   // LED en VERDE (todo normal)
      }
    }

    // ---- ESPERAR HASTA EL SIGUIENTE PERIODO ----
    // vTaskDelayUntil espera hasta "ultimo_despertar + periodo". Así el envío
    // es EXACTAMENTE cada 30 s, aunque leer y publicar haya tardado un poco
    // (con vTaskDelay normal se iría retrasando poco a poco).
    vTaskDelayUntil(&ultimo_despertar, periodo);
  }
}


// ============================================================================
//  14) SETUP: se ejecuta UNA vez al encender la placa
//  Prepara todo, crea las 2 tareas y se elimina a sí mismo.
// ============================================================================
void setup() {
  Serial.begin(115200);     // abrir el monitor serie a 115200 baudios
  delay(500);               // pequeña pausa para que el monitor serie esté listo
  Serial.println();

  neopixelWrite(LED_PIN, 0, 0, 0);   // LED apagado al arrancar

  dht.setup(DHT_PIN, DHTesp::DHT11); // decir a la librería en qué pin está y que es un DHT11

  // Crear las herramientas de FreeRTOS ANTES que las tareas que las usan
  semAutenticado = xSemaphoreCreateBinary();  // semáforo (empieza en ROJO)
  mutexMqtt      = xSemaphoreCreateMutex();   // candado (empieza libre)

  // xTaskCreate(función, "nombre", memoria de pila, parámetro, prioridad, manejador)
  //  - "nombre": aparece en los mensajes de DEBUG_STRING
  //  - 6144: bytes de memoria para la tarea (si se reinicia la placa, súbelo)
  xTaskCreate(taskMQTTService, "MQTT Service", 6144, NULL, PRIO_MQTT,   NULL);
  xTaskCreate(taskSensor,      "Sensor",       6144, NULL, PRIO_SENSOR, NULL);

  Serial.println(DEBUG_STRING + "Setup terminado. Tareas creadas.");

  // Eliminar la tarea actual (la que ejecuta setup y loop). Así loop() no se
  // ejecuta nunca: todo el trabajo lo hacen nuestras 2 tareas.
  vTaskDelete(NULL);
}


// ============================================================================
//  15) LOOP: vacío a propósito (vTaskDelete(NULL) impide que se ejecute)
// ============================================================================
void loop() {
}


/*
 * ############################################################################
 *  CÓMO PROBARLO SIN EL SISTEMA DEL PROFESOR (simulador en Node-RED)
 * ############################################################################
 *  1. Sube el programa y mira en el monitor serie el "Topic clave" y el
 *     "Topic respuesta" (p.ej. infind/esp32c3-D6E6CC/auth  y  .../auth/respuesta).
 *  2. En Node-RED:
 *       [mqtt in: infind/<tu-id>/auth] -> [change: payload = JSON
 *        {"token":"abc123","umbral_temp":25,"umbral_hum":60}]
 *        -> [mqtt out: infind/<tu-id>/auth/respuesta]
 *  3. En el monitor serie verás "AUTENTICADO" y cada 30 s los envíos.
 *  4. Con otro [mqtt in: infind/<tu-id>/#] + [debug] ves todo lo publicado.
 *  5. Para forzar la alarma: pon umbral_temp bajo (p.ej. 15) en el simulador,
 *     o calienta el sensor con los dedos.
 *
 *  QUÉ TOCAR SEGÚN EL ENUNCIADO (busca ">>> AJUSTAR")
 *  - CLAVE, nombre del campo "clave".
 *  - Los 4 topics en taskMQTTService().
 *  - Nombres "token", "umbral_temp", "umbral_hum" (o "umbrales") en procesa_mensaje().
 *  - Nombres de los campos de los mensajes en taskSensor() si los fijan.
 *  - DHT_PIN y PERIODO_ENVIO_MS.
 * ############################################################################
 */
