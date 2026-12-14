/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef Q6VOICE_H
#define Q6VOICE_H

int q6voice_get_port(unsigned int path, int stream);
int q6voice_set_port(unsigned int path, int stream, int be);
#endif
