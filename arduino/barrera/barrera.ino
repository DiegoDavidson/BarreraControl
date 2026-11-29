// Barrera de estacionamiento - TI3042 Evaluacion 3
// Arduino Uno + HC-05 (D4/D5, 38400 baudios) + HC-SR04 (D7/D6) + servo (D3)
// Lector RC522 simulado: comando SIMULAR:<uid> desde la app,
// o desde el Monitor Serie: T = tarjeta registrada, X = desconocida
//
// Protocolo: cada linea viaja como  MENSAJE*HHHH\n  donde HHHH es una firma de 16 bits
// calculada con una clave compartida (integridad + autenticidad). Linea con firma mala = se descarta.

#include <Servo.h>
#include <SoftwareSerial.h>

Servo barrera;
SoftwareSerial bt(4, 5);  // D4 <- TXD del HC-05 | D5 -> RXD del HC-05 (con divisor)

const int TRIG = 7, ECHO = 6, SERVO = 3;
const int DISTANCIA_AUTO = 10;                // cm
const unsigned long TIEMPO_CIERRE = 3000;     // ms sin detectar nada antes de cerrar
const unsigned long TIEMPO_REGISTRO = 15000;  // ms para pasar una tarjeta nueva
const unsigned long INTERVALO_SENSOR = 100;   // ms entre mediciones
const unsigned long TIEMPO_SIN_APP = 6000;    // ms sin recibir nada = app desconectada (la app manda PING cada 2 s)
const unsigned long TIEMPO_SERVO = 700;       // ms que el servo queda alimentado tras moverse (ahorro de energia)
const char CLAVE[] = "barrera-ti3042";        // ponytail: clave fija igual en la app; con mas tiempo, derivarla por sesion

enum Estado { LIBRE, ESPERANDO, ABIERTA, POR_CERRAR };
const char* NOMBRES[] = { "LIBRE", "ESPERANDO", "ABIERTA", "POR_CERRAR" };
Estado estado = LIBRE;
bool autoAhora = false;
bool modoRegistro = false;
unsigned long ultimaMedicion = 0, inicioCierre = 0, inicioRegistro = 0, inicioServo = 0;
String comando = "";          // linea que llega desde la app
String tarjetaSimulada = "";  // UID recibido con SIMULAR:<uid>, se usa una vez

// ---------- Estado de la conexion y almacenamiento temporal ----------
bool hayContacto = false;  // true despues del primer mensaje valido de la app
unsigned long ultimoContacto = 0;

// Eventos importantes que ocurren sin app: se guardan y se mandan al reconectar
const int MAX_PEND = 6;
String pendientes[MAX_PEND];
unsigned long horaPend[MAX_PEND];
int nPend = 0;

long ultimoCm = 0;                       // ultima distancia medida (0 = sin eco)
long cmEnviado = -100;
unsigned long ultimoEnvioDist = 0;
const unsigned long PERIODO_DIST = 1000;  // ms entre revisiones del dato a enviar

bool conectado() {
  return hayContacto && millis() - ultimoContacto < TIEMPO_SIN_APP;
}

// Firma de 16 bits (FNV-1a con la clave por delante). Misma funcion en la app.
uint16_t firma(const String& s) {
  uint32_t h = 2166136261UL;
  for (const char* p = CLAVE; *p; p++) { h ^= (uint8_t)*p; h *= 16777619UL; }
  for (unsigned i = 0; i < s.length(); i++) { h ^= (uint8_t)s[i]; h *= 16777619UL; }
  return (h ^ (h >> 16)) & 0xFFFF;
}

void mandar(const String& msg) {
  char f[7];
  sprintf(f, "*%04X", firma(msg));
  bt.println(msg + f);
}

void guardar(const String& msg) {
  if (nPend == MAX_PEND) {  // lleno: se descarta el mas antiguo
    for (int i = 1; i < MAX_PEND; i++) { pendientes[i - 1] = pendientes[i]; horaPend[i - 1] = horaPend[i]; }
    nPend--;
  }
  pendientes[nPend] = msg;
  horaPend[nPend++] = millis();
  Serial.println("[Guardado sin app] " + msg);
}

// Al volver la app: cada evento sale como PEND:<segundos atras>:<mensaje>
void vaciarPendientes() {
  for (int i = 0; i < nPend; i++) {
    mandar("PEND:" + String((millis() - horaPend[i]) / 1000) + ":" + pendientes[i]);
    pendientes[i] = "";
  }
  if (nPend) Serial.println("[Pendientes enviados] " + String(nPend));
  nPend = 0;
}

// Manda un mensaje a la app y lo muestra en el Monitor Serie.
// guardable = si no hay app, se guarda para mandarlo despues.
void enviar(const String& msg, bool guardable = false) {
  Serial.println("-> " + msg);
  if (conectado()) mandar(msg);
  else if (guardable) guardar(msg);
}

void cambiarEstado(Estado nuevo) {
  estado = nuevo;
  Serial.print("[Estado] ");
  Serial.println(NOMBRES[estado]);
}

// El servo solo se alimenta mientras se mueve: menos consumo y menos temblor
void moverServo(int grados) {
  if (!barrera.attached()) barrera.attach(SERVO);
  barrera.write(grados);
  inicioServo = millis();
}

void abrir(const char* motivo) {
  moverServo(90);
  cambiarEstado(ABIERTA);
  enviar(String("ABIERTA:") + motivo, true);
}

void cerrar(const char* motivo) {
  moverServo(0);
  cambiarEstado(LIBRE);
  enviar(String("CERRADA:") + motivo, true);
}

bool hayAuto() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  // Timeout de 3000 us (~50 cm): no bloquea al Arduino y no se pierden datos del Bluetooth
  long cm = pulseIn(ECHO, HIGH, 3000) / 58;
  ultimoCm = cm;
  return cm > 0 && cm < DISTANCIA_AUTO;
}

// SIMULACION del RC522. Cuando llegue el lector, aqui se lee el UID real.
String leerTarjeta() {
  if (tarjetaSimulada != "") {  // desde la app
    String uid = tarjetaSimulada;
    tarjetaSimulada = "";
    return uid;
  }
  while (Serial.available()) {  // desde el Monitor Serie
    char c = toupper(Serial.read());
    if (c == 'T') return "A1 B2 C3 D4";
    if (c == 'X') return "00 00 00 00";
  }
  return "";
}

void procesarComando(String c) {
  if (c == "PING") {
    // solo sirve para avisar que la app sigue ahi (ya se anoto el contacto)
  } else if (c == "ABRIR") {
    if (estado != ABIERTA) abrir("APP");
  } else if (c == "ABRIR_TARJETA") {
    if (estado == ESPERANDO) abrir("TARJETA");
  } else if (c == "DENEGADO") {
    Serial.println("Acceso denegado por la app");
  } else if (c == "CERRAR") {
    if (autoAhora) enviar("NO_SE_PUEDE_CERRAR");  // nunca cerrar sobre un auto
    else if (estado == ABIERTA || estado == POR_CERRAR) cerrar("APP");
    else enviar(String("ESTADO:") + NOMBRES[estado]);
  } else if (c == "ESTADO") {
    enviar(String("ESTADO:") + NOMBRES[estado]);
  } else if (c == "LEER_TARJETA") {
    modoRegistro = true;
    inicioRegistro = millis();
    enviar("LISTO_PARA_LEER");
  } else if (c.startsWith("SIMULAR:")) {
    tarjetaSimulada = c.substring(8);
  } else {
    enviar("COMANDO_INVALIDO");
  }
}

// Llega una linea completa de la app: verifica la firma antes de hacerle caso
void lineaRecibida(String l) {
  l.trim();
  int p = l.lastIndexOf('*');
  String msg = l.substring(0, p < 0 ? 0 : p);
  char esperado[5];
  sprintf(esperado, "%04X", firma(msg));
  if (p < 0 || l.substring(p + 1) != String(esperado)) {
    Serial.println("[Descartado: firma invalida] " + l);
    return;
  }
  bool volvio = !conectado();
  ultimoContacto = millis();
  hayContacto = true;
  if (volvio) { Serial.println("[App conectada]"); vaciarPendientes(); }
  procesarComando(msg);
}

void setup() {
  Serial.begin(9600);
  bt.begin(38400);
  pinMode(TRIG, OUTPUT);
  pinMode(ECHO, INPUT);
  moverServo(0);
  Serial.println("Barrera lista");
  cambiarEstado(LIBRE);
}

void loop() {
  // 1) Comandos de la app (una linea, maximo 40 caracteres con firma)
  while (bt.available()) {
    char ch = bt.read();
    if (ch == '\n') { lineaRecibida(comando); comando = ""; }
    else if (ch != '\r' && comando.length() < 40) comando += ch;
  }

  // 2) Sensor cada INTERVALO_SENSOR (sin delay: el Bluetooth se sigue atendiendo)
  if (millis() - ultimaMedicion >= INTERVALO_SENSOR) {
    ultimaMedicion = millis();
    autoAhora = hayAuto();

    // 3) Tarjeta
    String uid = leerTarjeta();
    if (uid != "") {
      if (modoRegistro)             { enviar("UID:" + uid); modoRegistro = false; }
      else if (estado == ESPERANDO) {
        if (conectado()) enviar("TARJETA:" + uid);
        else enviar("SIN_APP:" + uid, true);  // sin app no se puede validar: no abre, queda anotado
      }
      else Serial.println("Tarjeta ignorada: no hay auto esperando");
    }

    // 4) Logica de la barrera (funciona sola aunque no haya app)
    switch (estado) {
      case LIBRE:
        if (autoAhora) { cambiarEstado(ESPERANDO); enviar("AUTO"); }
        break;
      case ESPERANDO:
        if (!autoAhora) { cambiarEstado(LIBRE); enviar("AUTO_SE_FUE"); }
        break;
      case ABIERTA:
        if (!autoAhora) { cambiarEstado(POR_CERRAR); inicioCierre = millis(); }
        break;
      case POR_CERRAR:
        if (autoAhora) cambiarEstado(ABIERTA);  // aparecio algo: no cerrar
        else if (millis() - inicioCierre > TIEMPO_CIERRE) cerrar("AUTO");
        break;
    }
  }

  // 5) Modo registro: si nadie pasa la tarjeta, se cancela
  if (modoRegistro && millis() - inicioRegistro > TIEMPO_REGISTRO) modoRegistro = false;

  // 6) Distancia para el panel: solo si cambio mas de 2 cm o cada 5 s (menos trafico y energia)
  if (conectado() && millis() - ultimoEnvioDist >= PERIODO_DIST) {
    if (abs(ultimoCm - cmEnviado) >= 2 || millis() - ultimoEnvioDist >= 5000) {
      cmEnviado = ultimoCm;
      ultimoEnvioDist = millis();
      mandar(String("DIST:") + ultimoCm);  // sin eco en el Monitor Serie para no llenarlo
    }
  }

  // 7) Servo sin alimentar cuando ya llego a su posicion
  if (barrera.attached() && millis() - inicioServo > TIEMPO_SERVO) barrera.detach();
}
