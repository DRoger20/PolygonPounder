#pragma once

/**
 * For programs built to open no console window of their own, such as the Player on Windows (a windowed application,
 * so a game started from Explorer shows only its window): when standard error leads nowhere because the program was
 * started from a terminal without redirection, attaches that terminal so log messages still show there. Does nothing
 * on other systems, when output is redirected (to a file, or a pipe as tests and FProcess read it), or when there is no
 * terminal to attach. Call it first thing in main.
 */
void AttachParentConsole();
