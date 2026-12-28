# Decrest

Plugin VST3 per macOS (Universal Binary, Apple silicon e Intel) che riduce in automatico il crest factor, cioè la distanza tra picchi e RMS, sul master e sui bus di gruppo.

> Stato: motore Clean / Punch e pannello analogico sono scritti ma non ancora compilati né provati.

## Uso

1. Metti Decrest come ultimo plugin sul master, oppure su un bus di gruppo.
2. Fai suonare la parte più forte del brano per una decina di secondi: il plugin impara i livelli da solo, senza soglia da regolare.
3. Premi **LOCK** prima dell'export, così ogni render è identico.

| Controllo | Funzione |
| --- | --- |
| CLEAN / PUNCH | Clean è il più trasparente, per il master e gli strumenti solisti. Punch conserva di più il colpo, per batteria, bus e mix |
| TARGET CREST | Crest factor da raggiungere (predefinito 9 dB). Più basso significa più denso e più forte |
| CEILING | Livello massimo in uscita, true peak (predefinito -1 dB) |
| AUTO | Limita la riduzione dei picchi a 6 dB per restare naturale. Spento, segue il target fino a 18 dB |
| MATCH | Riporta il volume a quello originale, per un confronto onesto con BYPASS |
| OVERSAMPLING | Off, 2x (predefinito) o 4x: precisione del taglio dei picchi. Non cambia la latenza |
| LOCK | Congela i livelli imparati e il volume di MATCH, che vengono salvati nel progetto |
| RELEARN | Dimentica i livelli e ricomincia, per esempio per un nuovo brano |

La latenza è sempre la stessa, circa 24 ms a 48 kHz, e la DAW la compensa.

In bypass il motore si ferma, senza cambiare la latenza. Senza segnale il plugin va in standby dopo circa 2,5 secondi e riparte da solo appena torna il suono.

## Installazione

Richiede macOS 10.13 o successivo su Intel, macOS 11 o successivo su Apple silicon.

1. Chiudi la DAW e apri `Decrest-1.0.0.pkg`. Il pacchetto non è notarizzato da Apple, quindi la prima volta macOS lo blocca.
2. Vai in Impostazioni di Sistema > Privacy e sicurezza, in fondo premi "Apri comunque" e conferma. Sui macOS meno recenti basta fare clic destro sul file e scegliere Apri.
3. Il plugin viene installato per tutti gli utenti in `/Library/Audio/Plug-Ins/VST3`. Se avevi copiato a mano una versione precedente in `~/Library/Audio/Plug-Ins/VST3`, cancellala.

`Decrest-VST3-only.zip` contiene solo il plugin, per chi preferisce copiarlo a mano. In quel caso serve questo comando:

```
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Decrest.vst3
```

## Compilazione

Servono Xcode e CMake 3.22 o successivo.

```sh
cmake -B build -G Xcode
cmake --build build --config Release --target Decrest_VST3 DecrestTests
ctest --test-dir build -C Release
```

L'algoritmo è in `src/DecrestEngine.h`, che di JUCE usa solo la FFT. Il pannello è disegnato in `design/panel.html`; `design/export.js` ne ricava le immagini in `assets/`.

## Licenza

AGPLv3, come richiesto dalla versione open source di [JUCE](https://juce.com). VST è un marchio di Steinberg Media Technologies GmbH.
