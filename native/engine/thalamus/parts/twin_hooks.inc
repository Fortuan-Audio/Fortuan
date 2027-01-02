// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// Spare computer: what the rest of the engine calls. The story is in parts/twin.inc.
static void twinNote(const Eng::LiveEv& e, int off, bool rolling);      // lead: a played note was taken, at this sample of the quantum
static void twinDue(BusGraph* g, int sample, long position);            // follow: the notes whose sample is in this quantum
static void twinSayPlay(double beat, double inMs);
static void twinSayStop(bool hush);
static void twinSayLoop(bool on, double a, double b);
static void twinAlive();                                                // the card asked for a block
static int twinChase(int frames);                                       // follow: samples to gain or give back in this block
static void twinEnd(float** out, int frames);                           // lead: where the song is; follow: silent until it takes over
