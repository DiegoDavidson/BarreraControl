# BarreraControl

App Android (Kotlin) para controlar una barrera de estacionamiento con acceso por tarjeta. Proyecto TI3042 Aplicaciones Móviles para IoT.

## Problemática

Abrir y cerrar la barrera desde el celular, permitir el ingreso solo a tarjetas autorizadas y dejar registro de quién entró y cuándo.

Dispositivos: celulares Android, Arduino Uno con módulo Bluetooth HC-05, sensor ultrasónico HC-SR04, servo y lector RC522.

## Cómo funciona

La conexión con el Arduino es **real**, por Bluetooth de bajo consumo (BLE) con el módulo HC-05 (conexión GATT, canal serie tipo HM-10). El Arduino es la fuente de verdad del estado de la barrera; la app manda órdenes y reacciona a sus mensajes.

1. **LIBRE:** barrera cerrada, sin auto.
2. **ESPERANDO:** el sensor detecta un auto. Al pasar una tarjeta, el Arduino manda su UID a la app.
3. La app valida el UID en la colección `tarjetas` de Firestore. Si está registrada y activa, le ordena abrir; si no, responde `DENEGADO`.
4. **ABIERTA:** el auto está pasando.
5. **POR_CERRAR:** el sensor ya no detecta el auto. Si pasan 3 s sin detectar nada, el Arduino cierra solo. Si detecta algo antes, vuelve a ABIERTA.
6. Desde la app también se puede abrir o cerrar manualmente. El Arduino rechaza el cierre si hay un auto bajo la barrera.

El HC-05 acepta un solo celular a la vez. Los demás celulares entran en **modo solo lectura** y ven el estado en tiempo real por Firestore (sin botones de control).

Si se corta la conexión, la app muestra "Reconectando..." y reintenta cada 3 s hasta conectar.

## Protocolo (texto, una línea por mensaje terminada en `\n`)

### App → Arduino

| Comando | Significado |
|---|---|
| `ABRIR` | Apertura manual |
| `CERRAR` | Cierre manual (el Arduino lo rechaza si hay un auto) |
| `ABRIR_TARJETA` | Respuesta a `TARJETA:<uid>` cuando la tarjeta es válida |
| `DENEGADO` | Respuesta a `TARJETA:<uid>` cuando la tarjeta no es válida |
| `ESTADO` | Pide el estado actual (se manda al conectar) |
| `LEER_TARJETA` | Modo registro: la próxima tarjeta leída se devuelve como `UID:<uid>` |
| `PING` | Latido cada 2 s: avisa al Arduino que la app sigue conectada |
| `SIMULAR:<uid>` | Solo mientras no esté el RC522: el Arduino lo trata como si el lector hubiera leído esa tarjeta |

### Arduino → App

| Mensaje | Significado |
|---|---|
| `ESTADO:<LIBRE\|ESPERANDO\|ABIERTA\|POR_CERRAR>` | Respuesta a `ESTADO` |
| `AUTO` | Llegó un auto (pasa a ESPERANDO) |
| `AUTO_SE_FUE` | El auto se fue sin pasar tarjeta (vuelve a LIBRE) |
| `TARJETA:<uid>` | Se pasó una tarjeta con un auto esperando; la app debe validarla |
| `UID:<uid>` | Tarjeta leída en modo registro |
| `LISTO_PARA_LEER` | Confirma el modo registro |
| `ABIERTA:<APP\|TARJETA>` | Se abrió, con el motivo |
| `CERRADA:<APP\|AUTO>` | Se cerró, con el motivo |
| `NO_SE_PUEDE_CERRAR` | Se rechazó `CERRAR` porque hay un auto |
| `COMANDO_INVALIDO` | El Arduino no entendió el comando |
| `DIST:<cm>` | Distancia del sensor (solo si cambió más de 2 cm o cada 5 s) |
| `SIN_APP:<uid>` | Pasaron una tarjeta sin app: no se pudo validar, no abrió (se guarda) |
| `PEND:<seg>:<mensaje>` | Evento guardado por el Arduino mientras no había app; `<seg>` = hace cuántos segundos ocurrió |

**Integridad y autenticidad:** toda línea, en ambos sentidos, viaja como `MENSAJE*HHHH`, donde `HHHH` es una firma de 16 bits (FNV-1a con clave compartida). Quien recibe recalcula la firma y descarta la línea si no coincide (dato corrupto o falso).

Los UID tienen el formato `XX XX XX XX` (hexadecimal en mayúsculas, separado por espacios).

El estado en Firestore (`barrera/barrera1`) y el historial (`eventos`) se escriben cuando llegan mensajes del Arduino, no al enviar un comando.

## Sketch del Arduino

Está en [`arduino/barrera/barrera.ino`](arduino/barrera/barrera.ino). Conexiones: HC-05 en D4/D5 (38400 baudios, TX del Arduino con divisor de voltaje), HC-SR04 en D7/D6 y servo en D3.

**El lector RC522 todavía se simula.** Hay dos formas de simular una tarjeta:

- Desde la app, con el botón "Simular tarjeta en el lector" (envía `SIMULAR:<uid>`).
- Desde el Monitor Serie del PC (9600 baudios): `T` = tarjeta `A1 B2 C3 D4`, `X` = tarjeta desconocida `00 00 00 00`.

En ambos casos el UID vuelve a la app como `TARJETA:<uid>`, igual que lo haría el lector real. Cuando llegue el RC522, solo hay que cambiar la función `leerTarjeta()` del sketch y poner `LECTOR_SIMULADO = false` en `Barrera.kt`.

## Funcionalidades

- Registro, login y recuperación de contraseña
- Abrir y cerrar la barrera por Bluetooth, con cierre automático manejado por el Arduino
- Estado sincronizado en tiempo real entre celulares (Firestore)
- Acceso con tarjeta: solo abre si está registrada y activa
- Gestión de tarjetas: agregar (lectura desde el Arduino), pausar, eliminar
- Historial de eventos
- Reconexión automática y modo solo lectura
- Cierre de sesión por inactividad (15 min), que también desconecta el Bluetooth

## Herramientas

- Kotlin + Android Studio
- Firebase Authentication y Cloud Firestore
- Bluetooth BLE con `BluetoothGatt`

## Seguridad (ISO 27001/27002/27400)

- Credenciales gestionadas por Firebase Auth; reglas de Firestore (`firestore.rules`): solo usuarios con sesión, historial no modificable
- Conexión HTTPS/TLS con Firebase
- Bluetooth: cada mensaje lleva firma con clave compartida (integridad + autenticidad); mensajes con firma inválida se descartan
- Datos personales: la app solo manda por Bluetooth comandos y UID de tarjetas; no se escriben UID ni comandos en el log del celular; nombres y correos solo viajan a Firebase por TLS
- Cierre de sesión por inactividad (15 min), que también desconecta el Bluetooth
- Permisos mínimos: INTERNET y BLUETOOTH_CONNECT (BLUETOOTH solo hasta Android 11)
- Límites conocidos: la clave está fija en la app y en el sketch, la firma es de 16 bits y no cifra el contenido ni evita repetir un mensaje capturado (replay). Mejora: clave por sesión + contador

## Falla de comunicación y continuidad operativa

| Falla | Qué pasa |
|---|---|
| Se pierde el Bluetooth | La app muestra "Reconectando..." y reintenta cada 3 s; los botones de control quedan deshabilitados |
| El Arduino deja de oír la app (6 s sin `PING`) | La barrera sigue funcionando sola: cierra a los 3 s sin auto y nunca cierra sobre un auto. Una tarjeta sin app **no abre** (no se puede validar) y queda anotada |
| Eventos mientras no hay app | El Arduino guarda hasta 6 (apertura, cierre, tarjeta sin app) y los manda como `PEND` al reconectar; la app los registra con la hora real en que ocurrieron |
| Sin internet en el celular | Firestore guarda los eventos en el teléfono y los sube solo al volver la red; en el historial aparecen con ⏳ hasta sincronizar |
| Otro celular | Entra en modo solo lectura y ve el estado por Firestore |

## Consumo de energía

- Arduino: sin `delay()` (mide el sensor cada 100 ms y atiende el Bluetooth siempre), el servo solo se alimenta mientras se mueve, y `DIST` solo se manda si cambió o cada 5 s
- App: los avisos del sensor y de conexión solo se procesan con la pantalla visible; BLE ya es de bajo consumo y el latido es de una línea cada 2 s

## Compatibilidad

`minSdk 24` (Android 7) hasta `targetSdk 37`. El permiso `BLUETOOTH_CONNECT` se pide solo en Android 12+; en versiones anteriores basta `BLUETOOTH`. Se conecta por MAC sin escanear, así que no requiere permiso de ubicación. Solo usa código Kotlin/Java (sin librerías nativas), por lo que corre igual en ARM y x86.

## Cómo ejecutar y probar

1. Cargar `barrera.ino` en el Arduino. El módulo se conecta por BLE usando su MAC (`MAC_HC05` en `Barrera.kt`), sin emparejarlo desde los Ajustes.
2. Publicar `firestore.rules` en Firebase Console y abrir el proyecto en Android Studio.
3. Iniciar sesión y en "Conectar la barrera" tocar **Conectar con el HC-05**.
4. En "Tarjetas autorizadas" → **Agregar tarjeta**: la app genera un UID simulado, que pasa por el Arduino, y se guarda con un nombre.
5. Acercar la mano al sensor y tocar **Simular tarjeta**: con una tarjeta registrada la barrera abre y queda "Entrada autorizada" en el historial; con una desconocida o pausada queda "Acceso denegado".
6. Simular una tarjeta sin auto delante: el Arduino la ignora.
7. Sacar la mano: a los 3 s la barrera cierra y queda "Cierre automático".
8. Abrir y cerrar desde la app; probar cerrar con la mano bajo la barrera.
9. Apagar y encender el Arduino: la app se reconecta sola.
   - Prueba de contingencia: con la app desconectada (ej. apagar el Bluetooth del celular) abrir y cerrar con la mano; al reconectar aparecen los eventos en el historial.
   - Prueba de integridad: en el Monitor Serie las líneas sin firma válida salen como `[Descartado: firma invalida]`.
10. En un segundo celular con otra cuenta, **Entrar sin conexión**: ve el estado en tiempo real con los botones deshabilitados.
