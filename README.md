# SONGE STUDIO 0.2

## Compilar en tu computadora
Requisitos: CMake 3.22+, Git y Visual Studio 2022 con "Desarrollo para escritorio con C++" (Windows) o Xcode (macOS).

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release

CMake descarga JUCE 8.0.4 solo. Resultado en `build/SongeStudio_artefacts/Release/`.

- VST3 Windows: copiar `VST3/SONGE STUDIO.vst3` a `C:\Program Files\Common Files\VST3\`
- VST3 macOS: copiar a `~/Library/Audio/Plug-Ins/VST3/`
- `Standalone/`: la misma app sin DAW. Por defecto silencia la entrada para evitar acople;
  activarla en Options > Audio/MIDI Settings (usar auriculares).

Sin instalar nada: subir esta carpeta a un repositorio de GitHub; la pestaña Actions compila
Windows y macOS y deja los archivos para descargar.

FL Studio: Options > Manage plugins > Find more plugins.

## Uso
- Perilla: arrastrar para girar; doble clic para escribir el valor; clic derecho para restablecer.
- `+` expande un módulo (todos sus parámetros), `-` lo minimiza.
- Reordenar la cadena: arrastrar los bloques de la barra inferior.
- EQ: arrastrar puntos; rueda = Q; doble clic = activar/desactivar banda.
- Audio externo: CARGAR AUDIO o arrastrar el archivo a la ventana. Suena a través de toda la cadena.
- Las grabaciones (entrada sin procesar) y los presets van a Documentos/SONGE STUDIO.

## Módulos nuevos
- AutoTune: Key, Scale (Custom Scale en la vista `+`), Retune, Humanize, Flex-Tune, Formant, Natural/Hard, referencia.
- Harmonizer: hasta 4 voces; modos Automatic, MIDI Control y Manual; estilos y controles por voz en la vista `+`.
  MIDI en FL Studio: en el wrapper del plugin asignar un MIDI input port y usar el mismo puerto en el canal MIDI Out.
- Noise Reduction: encenderlo, dejar sonar solo el ruido, LEARN, esperar 2 s, LEARN otra vez.
  Noise Profile "Automatico" (vista `+`) funciona sin aprender.
- De-Esser y Spatial.

## Latencia (a 48 kHz)
Saturación 1 ms (siempre), Noise Reduction +21 ms, AutoTune +37 ms, Harmonizer +37 ms (solo cuando están encendidos).
El DAW la compensa al mezclar. Para grabar escuchándote, apagá Noise Reduction y Harmonizer, o usá monitoreo directo.

## Límites conocidos
- AutoTune y Harmonizer están hechos para UNA voz monofónica; no funcionan bien sobre beats o coros ya mezclados.
- No se probó todavía con voces reales ni en DAWs. No es una réplica de Antares.
- El orden de la cadena no es automatizable. A/B vacía el historial de Undo.
- JUCE tiene licencia propia (AGPLv3 o comercial): revisarla antes de distribuir o vender el plugin.

## Pruebas
    cmake -S . -B build -DSONGE_TESTS=ON && cmake --build build --config Release
