# Decrest

Plugin VST3 per macOS (Universal Binary, Apple silicon e Intel) che riduce in automatico il crest factor, cioè la distanza tra picchi e RMS, sul bus master.

## Uso

1. Metti Decrest come ultimo plugin sul master.
2. Fai suonare la parte più forte del brano per una decina di secondi: il plugin impara i livelli da solo, senza soglia da regolare.
3. Premi **LOCK** prima dell'export, così ogni render è identico.

| Controllo | Funzione |
| --- | --- |
| TARGET CREST | Crest factor da raggiungere (predefinito 9 dB). Più basso significa più denso e più forte |
| CEILING | Livello massimo in uscita, true peak (predefinito -1 dB) |
| AUTO | Limita la riduzione dei picchi a 8 dB per restare naturale. Spento, segue il target fino a 18 dB |
| MATCH | Riporta il volume a quello originale, per un confronto onesto con BYPASS |
| LOCK | Congela i livelli imparati, che vengono salvati nel progetto |
| RELEARN | Dimentica i livelli e ricomincia, per esempio per un nuovo brano |

## Installazione

Richiede macOS 10.13 o successivo su Intel, macOS 11 o successivo su Apple silicon.

Copia `Decrest.vst3` in `~/Library/Audio/Plug-Ins/VST3/`. Il plugin non è notarizzato da Apple, quindi dopo la copia serve:

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Decrest.vst3
```

## Compilazione

Servono Xcode e CMake 3.22 o successivo.

```sh
cmake -B build -G Xcode
cmake --build build --config Release --target Decrest_VST3 DecrestTests
ctest --test-dir build -C Release
```

L'algoritmo è in `src/DecrestEngine.h`, senza dipendenze da JUCE.

## Licenza

AGPLv3, come richiesto dalla versione open source di [JUCE](https://juce.com). VST è un marchio di Steinberg Media Technologies GmbH.
