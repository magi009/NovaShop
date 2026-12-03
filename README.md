# NovaShop 0.6

Gestor de descargas de archivos personales para Switch. No instala ni convierte archivos.

- Switch 2: interfaz horizontal de 1920 × 1080. Switch original: 1280 × 720.
- Explora el catálogo TSV por categoría o por nombre, y usa enlaces directos HTTP/HTTPS.
- La vista de descargas muestra una transferencia activa, progreso, velocidad, tiempo estimado y cancelación.
- El explorador de microSD es de solo lectura y comienza en `sdmc:/switchrom/`.
- Google Drive, selección múltiple, cola y pausa/reanudación no están disponibles en esta versión.

## Catálogo y portadas

En `sdmc:/switch/NovaShop/catalog.tsv`, escribe un nombre de archivo y un enlace directo separados por tabulador; una entrada por línea. Opcionalmente añade una portada BMP sin comprimir de 24 bits, de hasta 1024 × 1024, a `sdmc:/switch/NovaShop/covers/`. El nombre debe coincidir con el archivo completo más `.bmp` (por ejemplo, `Mi respaldo.zip.bmp`).

## Controles

L/R cambia de sección. En inicio, A abre una categoría, X abre la entrada de URL y Y abre Descargas. En Catálogo, X busca, Y cambia de categoría, A descarga. B vuelve o cancela la descarga activa.

Las compilaciones se publican como artefactos de GitHub Actions. La compatibilidad en hardware debe verificarse por separado.
