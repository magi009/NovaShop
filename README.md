# NovaShop

Descargador de archivos para Nintendo Switch y Nintendo Switch 2. Cada consola
usa su propio NRO. La versión de Switch 2 se ejecuta desde el menú homebrew.

- **Y** busca por título o identificador en Knaben (incluido RuTracker), BT4G
  y TorrentFunk. Se muestran resultados por fuente y los errores de conexión.
- **A** abre un resultado para inspeccionar el contenido. Dentro puedes pulsar
  **Y** para mostrar solo archivos `.nup`, **A** para descargar el archivo
  seleccionado o **X** para descargar toda la carpeta de un torrent multifichero.
- **A** en el menú principal permite pegar un magnet, una URL HTTPS a un
  `.torrent` o una URL directa a un archivo. **X** abre el catálogo TSV local.
- **B** vuelve atrás o cancela la operación activa. La búsqueda y las descargas
  son gestionadas desde la consola. La aplicación guarda los archivos sin
  instalarlos ni ejecutarlos.

En Switch 2, BitTorrent guarda en `sdmc:/switchrom/Switch2/`. En Switch, guarda
en `sdmc:/switchrom/Switch1/`. Las URL directas y el catálogo TSV conservan
`sdmc:/switchrom/` para compatibilidad. Para un archivo de 4 GiB o más, usa una
microSD con un sistema de archivos compatible con ese tamaño. Las descargas de
BitTorrent necesitan pares disponibles y metadatos BitTorrent v1. No se
reanudan las descargas canceladas. Love-Games1 todavía no está integrado.

## Compilación

Instala devkitPro con `switch-dev`, `switch-curl`, `switch-libjson-c`,
`switch-libexpat` y `switch-mbedtls`. Para Switch 2 instala también
[ounce-devkit](https://github.com/ouncebrew/ounce-devkit). Ejecuta
`make PLATFORM=S2` o `make PLATFORM=S1`.

La compilación descarga una revisión fija del motor de
[NX Torrent Player](https://github.com/shodowlo/NX-torrent-player), bajo Apache
2.0, y aplica las adaptaciones locales de `deps/torrent-engine.patch`. La
licencia y el código del motor se conservan en `.deps/torrent-player/`. La
compilación incluye su almacén de certificados para comprobar HTTPS.
