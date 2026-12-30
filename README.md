# Kotor-reforged

Ricompilazione statica di Star Wars: Knights of the Old Republic (PC, 2003) per Windows a 64 bit, con miglioramenti.
Progetto amatoriale, non affiliato ai titolari del gioco. Serve la propria copia del gioco: qui non ci sono file del gioco né codice generato da esso.

*A static recompilation of the PC game for 64-bit Windows. Bring your own copy: no game files or generated code are kept here.*

## Stato

Si entra nel gioco, con audio e filmati. Fatto finora, sull'eseguibile GOG 1.03:

- Tutto il codice (circa 24.000 funzioni) è convertito in x64 e collegato in `kotor.img`, uguale per Linux e Windows.
- `runtime` sostituisce Windows per il programma convertito: file, memoria, thread, finestra, tastiera, mouse, eccezioni e OpenGL, con SDL 2.
- Il gioco va a schermo intero alla risoluzione dello schermo, con la scena più larga in 16:9 e l'interfaccia grande come nell'originale. Provato a 1920x1080 (solo con il Vulkan software).
- Con i dati del gioco si arriva dal menu alla prima zona (Endar Spire), su Linux e, con Wine, nella versione Windows. Provati: creazione rapida del personaggio, scena iniziale, dialoghi, movimento, inventario, salvataggio rapido e caricamento. Il resto della partita (combattimento, altre zone) non è stato provato.
- L'audio sostituisce la libreria Miles (`mss32`) con un mixer nostro: effetti, suoni 3D, musica e voci in streaming, MP3 e WAV. Tutti i 14.888 file di `streammusic`, `streamsounds` e `streamwaves` si decodificano. Provato registrando l'uscita, su Linux e con Wine: musica del menu, ambiente, prima battuta parlata; solo su Linux, i passi in 3D. Manca l'eco delle stanze.
- I filmati Bink (`binkw32`) sono letti da una parte ridotta di FFmpeg. I 63 filmati del gioco si decodificano per intero. Provati nel gioco, su Linux e con Wine: i tre iniziali e l'apertura di una nuova partita, con audio e salto (Esc o clic).
- Servono anche `patch.erf`, `modules`, `rims` e `lips`. Senza `patch.erf` quattro voci del menu non si vedono.
- La grafica usa un motore Vulkan scritto apposta: `runtime/gl_vulkan.cpp` tiene lo stato dell'OpenGL chiesto dal gioco, `runtime/shaders.cpp` ne ricava gli shader e `runtime/vulkan.cpp` parla con la scheda. Serve una scheda con Vulkan 1.1 e texture compresse BC. Le schermate provate coincidono con quelle di Zink (OpenGL di Mesa su Vulkan), tranne le parti animate. Provato solo con Vulkan via software, non ancora con una scheda video vera.

Manca il joystick. L'eseguibile Steam è cifrato e non è ancora supportato. La versione Windows non è stata provata su un vero Windows.

`tools/compare.py` esegue ogni funzione, originale e convertita, con gli stessi valori casuali: ne risultano diverse circa 16 per prova. Molte si fermano presto con valori casuali, quindi il confronto non copre tutto il codice.

## Uso

Servono Linux, gcc, g++, cmake, nasm, binutils, SDL 2, un driver Vulkan, e Python 3 con `capstone`, `pefile` e `unicorn`.

```
python3 tools/convert.py swkotor.exe build/kotor
tools/ffmpeg.sh linux
tools/glslang.sh linux
cmake -B build/linux && cmake --build build/linux
cp build/kotor/kotor.img build/linux/
build/linux/kotor-reforged /percorso/del/gioco
```

Per Windows si compila da Linux con mingw-w64 e il pacchetto di sviluppo mingw di SDL 2. Accanto al programma servono `SDL2.dll` e `kotor.img`:

```
tools/ffmpeg.sh windows
tools/glslang.sh windows
cmake -B build/windows -DCMAKE_TOOLCHAIN_FILE=cmake/mingw.cmake -DSDL2_DIR=.../lib/cmake/SDL2
```

Con `FullScreen=0` in `swkotor.ini` il gioco sta in una finestra grande `Width` per `Height`; `KOTOR_WINDOW=1280x720` lo fa per una volta sola.

`KOTOR_LOG=1` scrive che cosa fa il programma, `KOTOR_TRACE=Window|Message` anche le chiamate con quei nomi, `KOTOR_TEST=1` prova le eccezioni all'avvio, `KOTOR_OPENGL=1` disegna con l'OpenGL del sistema al posto di Vulkan (`zink`: con quello di Mesa su Vulkan), `KOTOR_GPU=1` sceglie la scheda video numero 1, `KOTOR_VALIDATE=1` accende i controlli di Vulkan.
`tools/glslang.sh` scarica e compila glslang, che compila gli shader; senza, resta solo l'OpenGL del sistema.
`tools/ffmpeg.sh` scarica e compila la parte di FFmpeg che serve; senza, il programma si compila lo stesso e salta i filmati.
Le cartelle `build/` contengono codice derivato dal gioco: non pubblicarle.

## Cartelle

- `tools`: analisi, conversione e prove
- `hints`: indirizzi e correzioni per l'analisi
- `runtime`: il programma che carica ed esegue `kotor.img`
- `runtime/x64`: macro usate dal codice convertito
- `third_party/srw`: SRW con le correzioni elencate nel suo README

Crediti e licenze di terzi: [THIRD_PARTY.md](THIRD_PARTY.md).
