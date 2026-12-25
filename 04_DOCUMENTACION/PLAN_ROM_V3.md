# Plan para terminar la ROM V3 del V2000

Escrito el 25/12/2026. Los detalles técnicos están en la sección 26 del Archivo Maestro.

**Dónde estamos:** la ROM está armada y pasa todas las pruebas que se pueden hacer sin teléfono. **Todavía no corrió en ningún teléfono**, así que no está lista para usar todos los días. Lo que falta es probarla en uno, por etapas, de lo menos a lo más riesgoso.

## Decisiones tomadas

| Tema | Decisión | Por qué | Seguridad |
|---|---|---|---|
| Base | Stock V05 | Tu teléfono vino con V05. V09 no trae ningún arreglo identificable y sí un módulo oculto que arma pedidos a internet con el identificador de la SIM | Alta en lo que se ve en los archivos. Falta el teléfono |
| Mensajes | 1.500 en hilos, código propio | El Stock guarda 200 y separa recibidos de enviados | Alta en el simulador |
| Dictado | Servidor propio con tres motores, el último adentro del servidor | Los servicios gratis cortan por límite. Con uno local al final siempre hay quien conteste | Alta en el funcionamiento. La precisión con tu voz está sin medir |
| Activar el dictado | Con un SMS | La ROM se graba una sola vez y no lleva claves | Alta |

## Etapas

### 0. Antes de tocar el teléfono
- Tener a mano el `.pac` del Stock V05 original: es la vuelta atrás. No tocar FDL, BOOT ni NV: la ROM V3 los deja iguales a los de fábrica.
- Usar un teléfono que haya venido con V05. **Uno que vino con V09 no:** puede tener una memoria que V05 no conoce.
- Guardar los contactos y mensajes que importen. Batería arriba de 60 %.

### 1. Que arranque (15 minutos)
Grabar el `.pac`, sin borrar NV. Prender, esperar 5 minutos sin tocar, apagar y prender dos veces.
**Bien si:** arranca siempre, tiene señal, hace y recibe una llamada, la hora está bien.
**Si falla:** volver al Stock V05 y anotar en qué pantalla quedó. Con eso se sigue desde los archivos.

### 2. Mensajes sin dictado (un día de uso)
Es la etapa que falló en versiones anteriores, por eso va sola. Con pocos mensajes primero:
1. Entrar y salir de Mensajes 20 veces.
2. Recibir un SMS con la lista abierta, con el hilo abierto y con el teléfono bloqueado.
3. Responder, reenviar, borrar un mensaje y una conversación. Mandar uno largo con ñ y tildes.
4. Escribir algo, salir sin mandar y volver: tiene que seguir ahí.
5. Apagar y prender: los mensajes siguen y en orden.

**Bien si:** ningún reinicio en un día.

### 3. Mensajes llenos (2 horas)
Pasar los 200 mensajes, que es el límite viejo, y después acercarse a 1.500. Medir cuánto tarda en abrir y mirar que el teléfono arranque con la memoria llena.
**Riesgo:** el arranque con muchos mensajes ya hizo que una ROM vieja se reiniciara sola. La causa conocida está corregida; el teléfono lo confirma.

### 4. Micrófono y 4G (1 hora, con el servidor andando)
1. Mandar el SMS de configuración y activar el dictado.
2. Dictar 3 segundos en un lugar con buena señal.
3. Dictar 30 segundos y 2 minutos.
4. Dictar y que entre una llamada en el medio. Dictar mientras suena una alarma.
5. Dictar en movimiento y en un lugar sin señal, y volver a tener señal.
6. Diez dictados seguidos, y después una llamada: que el micrófono ande normal.

**Bien si:** el texto llega o avisa por qué no, y nunca se reinicia.
**Riesgo:** es la parte más nueva. Si algo falla, el resto de la ROM funciona igual con el dictado sin activar.

### 5. Precisión (1 hora)
Grabar 20 o 30 mensajes tuyos y correr `evaluar` en el servidor (está en `dictado/LEEME.md`). Dice cuántas palabras de cada 100 salen mal con cada motor. Se deja primero al mejor y se cargan los nombres propios que usás.

### 6. Una semana de uso
Usarla como teléfono principal, con el Stock V05 a mano. Mirar batería, reinicios y mensajes perdidos. Recién ahí se puede decir que está terminada.

## Qué está probado y cómo

| Parte | Probado sin teléfono | Solo se sabe en el teléfono |
|---|---|---|
| Arranque | El `.pac` está bien armado y solo cambian 2 de sus 27 piezas | Que arranque |
| Mensajes | Pantallas, envíos, borrados, 1.500 SMS, 120.000 pasos al azar | Velocidad, memoria libre |
| Micrófono | La grabación con el programa de audio original, en un emulador | Cómo suena, si alcanza el volumen |
| 4G | El pedido de datos original, cortes, cambio de SIM, servidor caído | La señal, el APN de tu SIM, la batería |
| Dictado | Que el texto llegue siempre, con motores de prueba | Precisión con tu voz |

## Riesgos que quedan

1. **Que no arranque o se reinicie.** Se vuelve con el Stock V05. Los cargadores de arranque no se tocan, así que el modo de grabación sigue disponible.
2. **Memoria.** Al dictar pide hasta 550 KB. Si no hay, prueba con menos y, si tampoco, avisa en pantalla.
3. **El servidor.** Con uno solo, si se cae no hay dictado hasta que vuelva: el audio queda guardado mientras la pantalla siga abierta. Para que no pare nunca hacen falta dos, en empresas distintas. El teléfono ya acepta dos.
4. **Los borradores** viven en la memoria del teléfono prendido: si se apaga, se pierden.
5. **Mensajes muy largos:** se mandan de a 319 letras. Lo que sobra de un dictado queda esperando y se carga después de mandar lo anterior.
