// A web page inside the launcher, where the player chooses from where to download a mod.
// It is another process of this program, `--web`, so that a fault of the browser of the system does not close the launcher.
// It takes lines: "place x y w h", "hide", "show", "cancel", "back". It gives lines:
//   none               this system has nothing to show pages with
//   loaded             the page is there
//   broken WHY         it cannot be opened
//   start SIZE NAME    a download began, and goes to NAME.part in the folder; SIZE is 0 when it is not known
//   got BYTES, done, failed WHY
//   going, went, type, window    what the site does, for the log
//   open ADDRESS       the player pressed a link that wants another window
#pragma once
// The same lines, for a file that needs no page (`--fetch`): "broken" is then an address that gives no archive (any more)
int web_fetch(int count, char **words);         // address, folder, name of the site
int web_page(int count, char **words);          // window, address, folder for the downloads, size of the letters, x, y, w, h
