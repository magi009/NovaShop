# NovaShop 0.9

Gestor de descargas de archivos personales para Switch. No instala ni convierte archivos.

- Switch 2: interfaz horizontal de 1920 × 1080. Switch original: 1280 × 720.
- Explora el catálogo TSV por categoría o por nombre, y usa enlaces directos HTTP/HTTPS.
- La vista de descargas muestra una transferencia activa, progreso, velocidad, tiempo estimado y cancelación.
- El explorador de microSD es de solo lectura y comienza en `sdmc:/switchrom/`.
- Google Drive, lanzamiento de juegos comerciales, selección múltiple y cola no están disponibles en esta versión.

## Catálogo y portadas

En `sdmc:/switch/NovaShop/catalog.tsv`, escribe un nombre de archivo y un enlace directo separados por tabulador; una entrada por línea. Opcionalmente añade una portada BMP sin comprimir de 24 bits, de hasta 1024 × 1024, a `sdmc:/switch/NovaShop/covers/`. El nombre debe coincidir con el archivo completo más `.bmp` (por ejemplo, `Mi respaldo.zip.bmp`).

## Controles

L/R cambia de sección. En inicio, A abre una categoría, X abre la entrada de URL y Y abre Descargas. En Catálogo, X busca, Y cambia de categoría, A descarga. B vuelve o cancela la descarga activa.

Las compilaciones se publican como artefactos de GitHub Actions. La compatibilidad en hardware debe verificarse por separado.

## Fuentes online y carpetas separadas

En Servidores > Añadir catálogo TSV pega la URL directa de tu índice. También puedes editar `sdmc:/switch/NovaShop/servers.tsv` con una URL por línea (máximo ocho fuentes). Usa solo fuentes propias o autorizadas. Los índices online usan el mismo TSV que el catálogo local: `nombre<TAB>URL<TAB>switch1` o `nombre<TAB>URL<TAB>switch2`. La tercera columna es opcional: si falta, NovaShop pregunta la plataforma antes de bajar. En Catálogo, X busca por nombre y consulta las fuentes guardadas en la primera búsqueda de la sesión. ZR solo actualiza el catálogo. Puedes añadir una cuarta columna opcional con el título visible o alias; la búsqueda ignora diferencias de acentos y mayúsculas. Los tokens pueden coincidir con el título o con la extensión del archivo. No es un buscador de sitios externos ni de juegos comerciales en la web abierta.

Los archivos van a `sdmc:/switchrom/Switch 1/` o `sdmc:/switchrom/Switch 2/`. El explorador empieza en switchrom y muestra ambas carpetas.

## ZIP / RAR

Al terminar de bajar un ZIP o RAR, o al seleccionarlo en el explorador, puedes abrir su lista de archivos, descomprimir a una carpeta nueva o borrar el comprimido con confirmación. Puedes cancelar la extracción con B o X. No se sobrescriben archivos previos ni se borran los comprimidos al extraer. La portada BMP es opcional; también puedes usar el nombre sin .zip/.rar para la portada. Por ejemplo, una portada para `Mi juego.xci.zip` puede llamarse `Mi juego.xci.bmp`.

NovaShop pide clave para ZIP compatibles cuando se requiere; no la guarda. No se admiten RAR cifrados ni se garantiza WinZip AES en el paquete de Switch. Los comprimidos se abren para inspeccionar, no para ejecutar juegos.

## Listo al arrancar, sin pegar enlaces

Pulsa **ZL** en Inicio para descargar un archivo de texto pequeño directo del repositorio NovaShop. Usa **Catálogo → X** para buscar `Moonlight`, `NX Shell`, `JKSV`, `NXMP` o `Prueba NovaShop` sin configurar una fuente. Las cuatro aplicaciones son homebrew público para Switch original; que se puedan descargar desde NovaShop en Switch 2 no garantiza que se ejecuten en ella. El catálogo incorporado no indexa juegos comerciales ni promete acceso a descargas que no publican los autores.

Fuentes originales: [Moonlight](https://github.com/XITRIX/Moonlight-Switch/releases/tag/v1.5.0), [NX-Shell](https://github.com/joel16/NX-Shell/releases/tag/4.01), [JKSV](https://github.com/J-D-K/JKSV/releases/tag/12/02/2025) y [NXMP](https://github.com/proconsule/nxmp/releases/tag/v0.9.3).

## Archivos normales y grandes

Las descargas de URL directa y catálogo admiten cualquier extensión, sin instalar o ejecutar el archivo. Se comprueba el espacio disponible cuando la microSD y el servidor informan el espacio y el tamaño, respectivamente; se controla también durante la escritura. FAT32 no admite un único archivo de 4 GiB o más. Para pasar ese límite se necesita un sistema de archivos compatible, como exFAT en una consola que lo admita. No reformatees la microSD sin respaldarla.

El catálogo acepta dos columnas opcionales posteriores al título: tamaño exacto en **bytes decimales** y SHA-256 de 64 caracteres hexadecimales. Ejemplo de estructura (separa columnas con tabuladores): `nombre<TAB>URL<TAB>switch2<TAB>título<TAB>tamaño_bytes<TAB>sha256`. Si el tamaño o el hash no coincide, no se publica el archivo final. Una descarga interrumpida puede conservar un parcial oculto si hay un SHA-256 esperado o una ETag fuerte. Pulsa **Y** en Descargas para volver a intentarlo, o vuelve a abrir el mismo archivo (misma URL, nombre y carpeta) incluso tras reiniciar NovaShop. Si el servidor ignora el rango o cambia la representación, se vuelve a descargar desde cero. No se publica un archivo incompleto.

## Búsqueda en catálogos grandes

La búsqueda revisa todos los registros válidos del TSV local y hasta ocho catálogos remotos de hasta 1 MiB por fuente. El límite de 256 se aplica a las coincidencias, no a los registros leídos. Si hay más coincidencias, afina el nombre o la categoría. **ZR** actualiza las fuentes remotas; las búsquedas posteriores usan los índices de esta sesión. No es una búsqueda web general.
