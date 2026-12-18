# NH-07 Música — Reproductor de música y radio para M5Stack Tab5

App para la **M5Stack Tab5** (ESP32-P4, pantalla táctil 1280×720) que la convierte en un
reproductor de música y una radio por internet, sin móvil, sin cuenta y sin anuncios.

Forma parte de la colección de apps de **NANOHUMANO LABS** para el launcher
[`ESP32_P4_Launcher`](https://github.com/Nanohumano).

📺 **Vídeo:** https://youtube.com/shorts/QlbS_08Ujrk

![Música en la M5Stack Tab5](icon.png)

## Qué hace

- **Música de la microSD:** reproduce todos los `.mp3` que haya en `/sd/music` (y en sus
  subcarpetas). Lee el título y el artista de las etiquetas ID3, permite avanzar dentro de la
  canción (seek) y reproducir en modo aleatorio.
- **Radio por internet:** sintoniza las emisoras de `/sd/music/radios.txt` (streams MP3 o AAC,
  HTTP o HTTPS). Muestra el título de la canción que suena a partir de los metadatos ICY.
- **Diez emisoras de serie:** la primera vez se crea `radios.txt` con una lista de arranque
  (Cadena SER, LOS40 y sus variantes, Cadena Dial, Radiole, M80 Radio, Kiss FM, Radio Paradise).
  Puedes añadir, quitar o reordenar las tuyas editando el archivo.
- **Controles táctiles:** play/pausa, anterior, siguiente y volumen, todo en pantalla.

El audio lo descodifica el propio launcher (`CODC`, basado en `esp_audio_codec`, MP3 y AAC) y
la salida va por el bloque `AUDI`.

## El archivo de emisoras

`radios.txt` es un archivo de texto, una emisora por línea:

```
# Comentarios con #
Nombre de la emisora | https://url-del-stream.mp3
```

Admite streams MP3 y AAC, por HTTP o HTTPS. Si borras el archivo, la app vuelve a crear la
lista de arranque en el siguiente inicio.

## Compilar e instalar

Esta app se compila como parte del entorno del `ESP32_P4_Launcher` y se instala como un
`.papp` en la microSD de la Tab5. En este repo tienes el binario ya compilado:

| Archivo | Qué es |
|---|---|
| `main.c` | Código fuente de la app |
| `musica.papp` | Binario compilado, listo para copiar a la microSD |
| `icon.png` | Icono de la app en el launcher |
| `version.txt` | Versión de la app |

Copia `musica.papp` a la carpeta de apps de la microSD del launcher y ejecútala desde el menú.

## Licencia

MIT — ver [LICENSE](LICENSE). Copyright (c) 2026 Nanohumano Labs.

---

**NANOHUMANO LABS** · Electrónica DIY con ESP32 desde Mallorca
[YouTube](https://www.youtube.com/@Nanohumano) · [GitHub](https://github.com/Nanohumano)
