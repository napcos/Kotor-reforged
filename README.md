# Kotor-reforged

Ricompilazione statica di Star Wars: Knights of the Old Republic (PC, 2003) per Windows a 64 bit, con miglioramenti.
Progetto amatoriale, non affiliato ai titolari del gioco. Serve la propria copia del gioco: qui non ci sono file del gioco né codice generato da esso.

*A static recompilation of the PC game for 64-bit Windows. Bring your own copy: no game files or generated code are kept here.*

## Stato

Non si può ancora giocare. Fatto finora, sull'eseguibile GOG 1.03:

- `tools/analyze.py` trova il codice, le tabelle e gli indirizzi (circa 24.000 funzioni). Restano 16.991 byte non classificati, lo 0,5% del codice.
- SRW converte tutto il programma in assembly x64, che si assembla senza errori come ELF e come oggetto Windows.
- I dati coincidono con gli originali, tranne gli indirizzi del codice, che si sposta.
- `tools/compare.py` esegue ogni funzione, originale e convertita, con gli stessi valori casuali. Per ogni prova ne risultano diverse circa 16 su 24.285, e altre 6-14 sono troppo lunghe per il confronto.

Il confronto ha un limite: con valori casuali molte funzioni si fermano presto, a un accesso non valido o a una chiamata di sistema (circa 3.900 arrivano alla fine). Il codice dopo quel punto non è verificato.
Le differenze rimaste sembrano dovute alla prova stessa (resti sullo stack, gestori delle eccezioni della libreria C), ma non sono state dimostrate una per una.

Da fare: il supporto per Windows (file, memoria, finestra, input, OpenGL, audio, video), poi il menu principale. L'eseguibile Steam è cifrato e non è ancora supportato.

## Uso

Servono Linux, gcc, g++, nasm, binutils, Python 3 con `capstone`, `pefile` e `unicorn`.

```
python3 tools/convert.py swkotor.exe build/kotor
python3 tools/compare.py swkotor.exe build/kotor --count 99999
```

Con `-f win64` si ottiene l'oggetto per Windows. La cartella `build/` contiene codice derivato dal gioco: non pubblicarla.

## Cartelle

- `tools`: analisi, conversione e prove
- `hints`: indirizzi e correzioni per l'analisi
- `runtime/x64`: macro usate dal codice convertito
- `third_party/srw`: SRW con le correzioni elencate nel suo README

Crediti e licenze di terzi: [THIRD_PARTY.md](THIRD_PARTY.md).
