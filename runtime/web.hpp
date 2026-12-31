// A web page inside the launcher, where the player chooses from where to download a mod.
// It is another process of this program, `--web`, so that a fault of the browser of the system does not close the launcher.
// It takes lines: "place x y w h", "hide", "show", "cancel", "back". It gives lines:
//   none               this system has nothing to show pages with
//   loaded             the page is there
//   broken WHY         it cannot be opened
//   start SIZE NAME    a download began, and goes to NAME.part in the folder; SIZE is 0 when it is not known
//   got BYTES, done, failed WHY
//   open ADDRESS       the player pressed a link that wants another window
#pragma once
int web_page(int count, char **words);          // window, address, folder for the downloads, size of the letters, x, y, w, h
