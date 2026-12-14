/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2025 MuseScore Limited
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include <unordered_set>

#include <QtGlobal>

#include "importtef.h"
#include "measurehandler.h"
#include "readinglist.h"
#include "tuplethandler.h"

#include "libmscore/arpeggio.h"
#include "libmscore/articulation.h"
#include "libmscore/box.h"
#include "libmscore/chord.h"
#include "libmscore/clef.h"
#include "libmscore/durationtype.h"
#include "libmscore/excerpt.h"
#include "libmscore/fingering.h"
#include "libmscore/glissando.h"
#include "libmscore/keysig.h"
#include "libmscore/letring.h"
#include "libmscore/measure.h"
#include "libmscore/measurebase.h"
#include "libmscore/note.h"
#include "libmscore/part.h"
#include "libmscore/rest.h"
#include "libmscore/slur.h"
#include "libmscore/staff.h"
#include "libmscore/stafftext.h"
#include "libmscore/stringdata.h"
#include "libmscore/tempotext.h"
#include "libmscore/text.h"
#include "libmscore/textframe.h"
#include "libmscore/tie.h"
#include "libmscore/timesig.h"
#include "libmscore/volta.h"

using namespace Ms;

namespace tabledit {
#if defined(Q_OS_WIN)
using Ms::Chord;
#endif

int8_t TablEdit::readInt8()
{
    char result {0};
    _file->read((char*)&result, 1);
    //qDebug() << "TablEdit::readInt8() done: " << QString::number(static_cast<int>(result), 16);
    return static_cast<int>(result);
}

uint8_t TablEdit::readUInt8()
{
    char result {0};
    _file->read((char*)&result, 1);
    //qDebug() << "TablEdit::readUInt8() done: " << QString::number(static_cast<unsigned int>(result), 16);
    return static_cast<unsigned int>(result);
}

uint16_t TablEdit::readUInt16()
{
    uint8_t b2 {readUInt8()};
    uint8_t b1 {readUInt8()};
    uint16_t result = (static_cast<uint16_t>(b1) << 8) + b2;
    //qDebug() << "TablEdit::readUInt16() done: " << QString::number(result, 16);
    return result;
}

uint32_t TablEdit::readUInt32()
{
    uint16_t w2 {readUInt16()};
    uint16_t w1 {readUInt16()};
    uint32_t result = (static_cast<uint32_t>(w1) << 16) + w2;
    //qDebug() << "TablEdit::readUInt32() done: " << QString::number(static_cast<unsigned int>(result), 16);
    return result;
}

// read sized and null-terminated utf8 text from the current position

std::string TablEdit::readUtf8Text()
{
    std::string result;
    uint16_t size = readUInt16();
    for (uint16_t i = 0; i < size - 1; ++i) {
        result += readUInt8();
    }
    readUInt8(); // skip null
    // qDebug("size %d result '%s'", size, result.c_str());
    return result;
}

// read sized and null-terminated utf8 text
// input is the position where the text's position in the file is stored

std::string TablEdit::readUtf8TextIndirect(uint32_t positionOfPosition)
{
    _file->seek(positionOfPosition);
    uint32_t position = readUInt32();
    if (position) {
        _file->seek(position);
        // qDebug("position %d", position);
        return readUtf8Text();
    } else {
        return "";
    }
}

// return the part index for the instrument containing stringIdx

int TablEdit::partIdx(size_t stringIdx, bool& ok) const
{
    ok = true;
    int result { 0 };
    unsigned int lowerBound { 1 };
    unsigned int upperBound { 0 };

    for (const auto& instrument : tefInstruments) {
        upperBound += instrument.stringNumber;
        if (lowerBound <= stringIdx && stringIdx <= upperBound) {
            // qDebug("string %zu lower %zu upper %zu found result %zu", stringIdx, lowerBound, upperBound, result);
            return result;
        }
        ++result;
        lowerBound += instrument.stringNumber;
    }
    ok = false;
    result = 0;
    // qDebug("string %zu not found result %zu", stringIdx, result);
    return result;
}

// return total number of strings in previous parts

int TablEdit::stringNumberPreviousParts(int partIdx) const
{
    int result { 0 };
    for (int i = 0; i < partIdx; ++i) {
        result += tefInstruments.at(i).stringNumber;
    }
    // qDebug("partIdx %zu result %d", partIdx, result);
    return result;
}

// debug: use color cr to show voice

#if 0
static QColor toColor(const int voice)
{
    // debug: color notes based on voice number
    switch (voice) {
    case 0: return Qt::blue;
    case 1: return Qt::green;
    case 2: return Qt::red;
    case 3: return { 150, 150, 0, 255 };
    default: return Qt::black;
    }
}

#else
static QColor toColor(const int)
{
    // no debug: color notes black
    return Qt::black;
}
#endif

// create a VoiceAllocator for every instrument

void TablEdit::initializeVoiceAllocators(std::vector<VoiceAllocator>& allocators)
{
    for (size_t i = 0; i < tefInstruments.size(); ++i) {
        VoiceAllocator allocator;
        allocators.push_back(allocator);
    }
}

void TablEdit::allocateVoices(std::vector<VoiceAllocator>& allocators)
{
    std::vector<const TefNote*> column;
    int currentPosition { -1 };
    int currentPart { 0 };
    for (const TefNote& tefNote : tefContents) {
        // a new column is started when either the postion or the part changes
        bool ok { true };
        const auto part = partIdx(tefNote.string, ok);
        if (!ok) {
            qDebug("error: invalid string %d", tefNote.string);
            continue;
        }
        if (tefNote.position != currentPosition || part != currentPart) {
            // handle the previous column
            allocators[currentPart].addColumn(column);
            // start a new column
            currentPosition = tefNote.position;
            currentPart = part;
            column.clear();
        }
        column.push_back(&tefNote);
    }
    // handle the last column
    allocators[currentPart].addColumn(column);
}

static void connectTie(Chord* chord, Note* note)
{
    Segment* segment { chord->segment() };
    auto startTrack { VOICES* (chord->track() / VOICES) };
    auto endTrack { startTrack + VOICES - 1 };
    // qDebug("segment %p tick %d string %d startTrack %zu track %zu endTrack %zu",
    //     segment, segment->tick().ticks(), note->string(), startTrack, chord->track(), endTrack);

    for (Segment* seg = segment->prev1(); seg; seg = seg->prev1()) {
        for (auto track = startTrack; track <= endTrack; ++track) {
            Element* el = seg->element(track);
            if (el && el->isChord()) {
                Chord* firstChord = toChord(el);
                // qDebug("firstChord %p tick %d track %zu", firstChord, firstChord->tick().ticks(), track);
                for (Note* firstNote : firstChord->notes()) {
                    // qDebug("- string %d", firstNote->string());
                    if (firstNote->string() == note->string()) {
                        Tie* tie = new Tie(chord->score());
                        tie->setEndNote(note);
                        firstNote->add(tie);
                        // qDebug(" -> tie %p", tie);
                        return;
                    }
                }
            }
        }
    }
}

static QString fingeringTextLH(int leftFinger)
{
    switch (leftFinger) {
    case 0: return "0";
    case 1: return "1";
    case 2: return "2";
    case 3: return "3";
    case 4: return "4";
    default: return "invalid"; // shouldn't happen
    }
}

static QString fingeringTextRH(int rightFinger)
{
    switch (rightFinger) {
    case 0: return "p";
    case 1: return "i";
    case 2: return "m";
    case 3: return "a";
    case 4: return "c";
    default: return "invalid"; // shouldn't happen
    }
}

static Note* addNoteToChord(Chord* chord, const TefNote* tefNote, int stringOffset, int pitch, QColor color,
                           std::vector<Note*>& tiedNotes)
{
    // qDebug("pitch %d", pitch);
    Note* note = new Note(chord->score());
    if (note) {
        note->setTrack(chord->track());
        note->setPitch(pitch);
        note->setTpcFromPitch();
        note->setFret(tefNote->fret);
        note->setString(tefNote->string - stringOffset - 1);
        note->setColor(color);
        if (tefNote->tie) {
            tiedNotes.push_back(note);
        }
        if (tefNote->fingeringLH) {
            Fingering* fi = new Fingering(chord->score());
            QString finger { fingeringTextLH(tefNote->fingeringLH - 1) };
            fi->setPlainText(finger);
            note->add(fi);
        }
        if (tefNote->fingeringRH) {
            Fingering* fi = new Fingering(chord->score());
            QString finger { fingeringTextRH(tefNote->fingeringRH - 1) };
            fi->setPlainText(finger);
            note->add(fi);
        }
        chord->add(note);
    }
    return note;
}

static void addGraceNotesToChord(Chord* chord, int pitch, int fret, int string, QColor color)
{
    Chord* cr { nullptr };
    if (chord->graceNotes().size() == 0) {
        TDuration durationType(TDuration::DurationType::V_INVALID);
        const int ticks { 240 };
        durationType.setVal(ticks);
        cr = new Chord(chord->score());
        cr->setTrack(chord->track());
        cr->setNoteType(NoteType::APPOGGIATURA);
        cr->setDurationType(TDuration::DurationType::V_EIGHTH);
        cr->setTicks(durationType.fraction());
        chord->add(cr);
    } else {
        cr = chord->graceNotes().at(0);
    }
    Note* note = new Note(chord->score());
    note->setTrack(chord->track());
    //xmlSetPitch(note, sao.s.toLatin1(), sao.a, sao.o);
    note->setPitch(pitch);
    note->setTpcFromPitch();
    note->setFret(fret);
    note->setString(string);
    note->setColor(color);
    cr->add(note);
}

static Rest* addRest(Segment* segment, int track, TDuration tDuration, Fraction length, QColor color, bool visible = true)
{
    Rest* rest = new Rest(segment->score());
    if (rest) {
        rest->setTrack(track);
        rest->setDurationType(tDuration);
        rest->setTicks(length);
        rest->setColor(color);
        rest->setVisible(visible);
        segment->add(rest);
    }
    return rest;
}

static void addVolta(Score* score, Measure* measure, const Ending& ending)
{
    constexpr int voltaTrackIdx = 0;

    Measure* endMeasure = measure;
    for (int countdown = ending.duration - 1; countdown > 0; countdown--) {
        Measure* next = endMeasure->nextMeasure();
        if (!next) {
            qDebug("Ending at TBD specifies non-existent end measure.");
            return;
        }
        endMeasure = next;
    }

    Volta* volta = new Volta(score);
    volta->setTrack(voltaTrackIdx);
    volta->setTick(measure->tick());
    volta->setTick2(endMeasure->endTick());
    volta->setVisible(true);
    volta->setEndings({ ending.number });
    if (ending.number == 1) {
        volta->setVoltaType(Volta::Type::CLOSED);
    }
    QString text;
    text += QString("%1").arg(ending.number);
    volta->setText(text);
    score->addElement(volta);
}

// note MuseScore Evolution does not have MuseScore 4.x' capo support yet

void TablEdit::createCapos()
{
    for (size_t part = 0; part < tefInstruments.size(); ++part) {
        int capo { tefInstruments.at(part).nCapo };
        if (capo > 0) {
            Measure* measure = score->firstMeasure();
            Segment* segment = measure->getSegment(SegmentType::ChordRest, measure->tick());
            const size_t track = part * VOICES;

            StaffText* staffText = new StaffText(score);
            staffText->setCapo(capo + 1);
            QString text = QString("Capo %1").arg(capo);
            staffText->setPlainText(text);
            staffText->setTrack(track);
            segment->add(staffText);
        }
    }
}

// string tuning contains higher values for lower sounding strings
// for guitar:
// E4 = 32 (MIDI 64)
// B3 = 37
// G3 = 41
// D3 = 46
// A2 = 51
// E2 = 56 (MIDI 40)
// thus to go from tuning value to MIDI pitch: pitch = 96 - tuning
// todo: check interaction with fMiddleC

static int stringTuningToMidi(int tuning)
{
    return 96 - tuning;
}

void TablEdit::createContents(const MeasureHandler& measureHandler)
{
    if (tefInstruments.size() == 0) {
        qDebug("error: no instruments");
        return;
    }

    std::vector<VoiceAllocator> voiceAllocators;
    initializeVoiceAllocators(voiceAllocators);
    allocateVoices(voiceAllocators);

    for (int part = 0; part < static_cast<int>(tefInstruments.size()); ++part) {
        // qDebug("part %zu", part);
        std::vector<Note*> tiedNotes;
        for (int voice = 0; voice < VOICES; ++voice) {
            // qDebug("- voice %zu", voice);
            auto& voiceContent { voiceAllocators.at(part).voiceContent(voice) };
            TupletHandler tupletHandler;
            for (size_t k = 0; k < voiceContent.size(); ++k) {
                // qDebug("  - chord %zu", k);
                // tefNotes is either a rest or a chord of one or more notes
                const std::vector<const TefNote*>& tefNotes { voiceContent.at(k) };

                if (tefNotes.size() == 0) {
                    continue; // shouldn't happen
                }

                const TefNote* const firstNote { tefNotes.at(0) };
                Fraction length { firstNote->length, 64 }; // length is in 64th
                if (firstNote->dots == 1) {
                    length *= Fraction{ 3, 2 };
                } else if (firstNote->dots == 2) {
                    length *= Fraction{ 7, 4 };
                }

                TDuration tDuration(length);
                if (firstNote->dots) {
                    tDuration.setDots(firstNote->dots);
                }

                const auto idx { measureHandler.measureIndex(firstNote->position, tefMeasures) };
                if (idx == -1) {
                    qDebug("error: no measure (index equals -1)");
                    continue; // shouldn't happen
                }
                const Fraction gapCorrection { measureHandler.sumPreviousGaps(idx), 64 };
                const auto positionCorrection = tupletHandler.doTuplet(firstNote);

                Fraction tick { firstNote->position, 64 }; // position is in 64th
                tick += positionCorrection;
                tick -= gapCorrection;
                // qDebug("    positionCorrection %d/%d tick %d/%d length %d/%d",
                //     positionCorrection.numerator(), positionCorrection.denominator(),
                //     tick.numerator(), tick.denominator(),
                //     length.numerator(), length.denominator()
                //     );

                Measure* measure { score->tick2measure(tick) };
                if (!measure) {
                    qDebug("error: no measure");
                    continue;
                } else {
                    // qDebug("measure %p", measure);
                }
                Segment* segment { measure->getSegment(SegmentType::ChordRest, tick) };
                if (!segment) {
                    qDebug("error: no segment");
                    continue;
                }

                const auto track = part * VOICES + voice;
                if (segment->element(track)) {
                    qDebug("segment not empty");
                    continue;
                }

                if (firstNote->rest) {
                    // qDebug("    - rest position %d string %d fret %d", firstNote->position, firstNote->string, firstNote->fret);
                    Rest* rest = addRest(segment, track, tDuration, length, toColor(voice));
                    if (rest)
                        tupletHandler.addCr(measure, rest);
                } else {
                    // qDebug("    - note(s) position %d string %d fret %d", firstNote->position, firstNote->string, firstNote->fret);
                    Chord* chord = new Chord(score);
                    if (chord) {
                        chord->setTrack(track);
                        chord->setDurationType(tDuration);
                        chord->setTicks(length);
                        segment->add(chord);

                        const TefInstrument& instrument { tefInstruments.at(part) };
                        if (instrument.stringNumber < 1 || 12 < instrument.stringNumber) {
                            qDebug("error: invalid instrument.stringNumber %d", instrument.stringNumber);
                            continue;
                        }

                        for (const auto note : tefNotes) {
                            const auto stringOffset = stringNumberPreviousParts(part);
                            const auto string { note->string - stringOffset - 1 }; // instrument-relative zero-based string number
                            int unFrettedPitch = stringTuningToMidi(instrument.tuning.at(string)); // + note->fret;
#if 0
                            // this should not be done on MuseScore Evolution
                            const int capo { instrument.nCapo };
                            if (capo > 0) {
                                unFrettedPitch += capo;
                            }
#endif
                            const int frettedPitch { unFrettedPitch + note->fret };
                            //qDebug("      -> string %d fret %d pitch %d", note->string, note->fret, frettedPitch);
                            Note* mn { addNoteToChord(chord, note, stringOffset, frettedPitch, toColor(voice), tiedNotes) };
                            if (note->hasGrace) {
                                int gracePitch = unFrettedPitch + note->graceFret;
                                addGraceNotesToChord(chord, gracePitch, note->graceFret, string, toColor(voice));
                            }
                            if (mn && (note->effect() != EffectType::NONE || note->combinationEffect() != EffectType::NONE)) {
                                effectMap.insert({ note, mn });
                            }
                        }
                        tupletHandler.addCr(measure, chord);
                    }
                }
            }
        }
        for (const auto note : tiedNotes) {
            connectTie(note->chord(), note);
        }
    }
}

// return the next chord (grace or regular) with a note on the same string as start

Chord* nextChordOnString(const Note* const start)
{
    for (Segment* segment = start->chord()->segment()->next1(); segment; segment = segment->next1()) {
        if (segment->isChordRestType()) {
            const auto strack { VOICES * (start->track() / VOICES) };
            const auto etrack { strack + VOICES };
            for (auto track = strack; track < etrack; ++track) {
                Element* el { segment->element(track) };
                if (el && el->isChord()) {
                    auto nextChord = toChord(el);
                    if (!nextChord->graceNotesBefore().empty()) {
                        const auto nextGraceChord { nextChord->graceNotesBefore().first() };
                        for (auto note : nextGraceChord->notes()) {
                            if (note->string() == start->string() /* && (note->harmonic() == start->harmonic()) */) {
                                return nextGraceChord;
                            }
                        }
                    }
                    for (auto note : nextChord->notes()) {
                        if (note->string() == start->string() /* && (note->harmonic() == start->harmonic()) */) {
                            return nextChord;
                        }
                    }
                }
            }
        }
    }
    return nullptr;
}

// get a SegmentType::ChordRest segment at tick f, where f may be in a next measure

static Segment* getCrSegment(Measure* measure, const Fraction& f)
{
    for (auto m = measure; m; m = m->nextMeasure()) {
        if (m->tick() <= f && f < (m->tick() + m->ticks())) {
            return m->getSegment(SegmentType::ChordRest, f);
        }
    }
    return nullptr;
}

// adapted copy of GPConverter::addContinuousSlideHammerOn()

static void addContinuousSlideHammerOn(Score* _score, const std::map<const TefNote* const, Note*>& effectMap)
{
    auto searchEndNote = [] (Note* start) -> Note* {
        ChordRest* nextCr;
        if (toChord(start->parent())->ChordRest::isGrace()) {
            //! this case when start note is a grace note so end note can be next note in grace notes
            //! or parent note of grace notes
            Chord* startChord =  toChord(start->parent());

            Chord* parentGrace = toChord(start->parent()->parent());

            auto it = parentGrace->graceNotes().begin();
            for (; it != parentGrace->graceNotes().end(); ++it) {
                if (*it == startChord) {
                    break;
                }
            }

            if (it == parentGrace->graceNotes().end()) {
                nextCr = nullptr;
            } else if (std::next(it) == parentGrace->graceNotes().end()) {
                nextCr = parentGrace;
            } else {
                nextCr = *(++it);
            }
        } else {
            nextCr = nextChordOnString(start);
        }

        if (!nextCr) {
            return nullptr;
        }

        if (!nextCr->isChord()) {
            return nullptr;
        }
        auto nextChord = toChord(nextCr);
        for (auto note : nextChord->notes()) {
            if (note->string() == start->string() /* && (note->harmonic() == start->harmonic()) */) {
                return note;
            }
        }

        return nullptr;
    };

    for (const auto& slide : effectMap) {
        const TefNote* const tefNote { slide.first };
        Note* startNote = slide.second;
        //qDebug("has effect: tefNote %p simple %d complex %d startNote %p tick %s track %d string %d fret %d",
        //     slide.first, tefNote->simpleEffect, tefNote->complexEffect,
        //     startNote, qPrintable(startNote->tick().toString()),
        //     startNote->track(), startNote->string(), startNote->fret());
        if (!(tefNote->effect() == EffectType::HAMMER_ON
              || tefNote->effect() == EffectType::PULL_OFF
              || tefNote->combinationEffect() == EffectType::HAMMER_ON
              || tefNote->combinationEffect() == EffectType::PULL_OFF
              || tefNote->effect() == EffectType::SLIDE)) {
            continue;
        }

        Note* endNote = searchEndNote(startNote);
        //qDebug("has effect: tefNote %p simple %d complex %d endNote %p tick %s track %d string %d fret %d",
        //     slide.first, tefNote->simpleEffect, tefNote->complexEffect,
        //     endNote, qPrintable(endNote->tick().toString()),
        //     endNote->track(), endNote->string(), endNote->fret());
        if (!endNote || startNote->string() == -1 || startNote->fret() == endNote->fret()) {
            // such kind of slides shouldn't exist
            qDebug("invalid hammer-on pull-off or slide");
            continue;
        }

        Fraction startTick = startNote->chord()->tick();
        Fraction endTick = endNote->chord()->tick();
        int track = startNote->track();

        /// Layout info
        if (tefNote->effect() == EffectType::SLIDE) {
            Glissando* gl = new Glissando(_score);
            gl->setAnchor(Spanner::Anchor::NOTE);
            gl->setStartElement(startNote);
            gl->setTrack(track);
            gl->setTrack2(endNote->track());
            gl->setTick(startTick);
            gl->setTick2(endNote->chord()->tick());
            gl->setEndElement(endNote);
            gl->setParent(startNote);
            //gl->setText("Sl"); // apparently no effect
            gl->setGlissandoType(GlissandoType::STRAIGHT);
            // gl->setGlissandoStyle(startNote->part()->instrument(startTick)->glissandoStyle()); // todo (?) class Ms::Instrument’ has no member named ‘glissandoStyle
            _score->addElement(gl);
        }

        if (tefNote->effect() == EffectType::HAMMER_ON || tefNote->effect() == EffectType::PULL_OFF
            || tefNote->combinationEffect() == EffectType::HAMMER_ON || tefNote->combinationEffect() == EffectType::PULL_OFF) {
            Chord* startChord = startNote->chord();
            QString hammerOnPullOffText = (tefNote->simpleEffect == 1 || (tefNote->complexEffect & 0xF0) == 0x10) ? "H" : "P";

            Slur* hammerOnPullOff = new Slur(_score);
            qDebug("start slur %p", hammerOnPullOff);
            hammerOnPullOff->setTrack(startNote->track());
            hammerOnPullOff->setTrack2(endNote->track());
            hammerOnPullOff->setTick(startNote->tick());
            hammerOnPullOff->setTick2(endTick);
            hammerOnPullOff->setStartElement(startChord);
            hammerOnPullOff->setEndElement(endNote->chord());
            _score->addElement(hammerOnPullOff);

            // MuseScore Evolution does not support hammer-on / pull-off as distinct types
            // approach by using slur plus staff text

            Measure* m { startChord->measure() };
            Segment* segment { getCrSegment(m, (startNote->tick() + endNote->tick()) / 2) };
            if (!segment) {
                qDebug("error: no segment");
                continue;
            }

            StaffText* staffText = new StaffText(_score);
            QString text = QString(hammerOnPullOffText);
            staffText->setPlainText(text);
            staffText->setTrack(startNote->track());
            segment->add(staffText);
        }
    }
}

static void addHarmonics(const std::map<const TefNote* const, Note*>& effectMap)
{
    const auto addHarmonicText = [](Note* msNote, const char* text) {
        msNote->setHeadGroup(NoteHead::Group::HEAD_DIAMOND);
        Segment* segment = msNote->chord()->segment();
        StaffText* staffText = new StaffText(msNote->score());
        staffText->setPlainText(QString { text });
        staffText->setTrack(msNote->chord()->track());
        segment->add(staffText);
    };

    for (const auto& slide : effectMap) {
        const TefNote* const tefNote { slide.first };

        Note* msNote = slide.second;
        if (tefNote->effect() == EffectType::NATURAL_HARMONIC
            || tefNote->combinationEffect() == EffectType::NATURAL_HARMONIC) {
            addHarmonicText(msNote, "N.H.");
        }
        if (tefNote->effect() == EffectType::ARTIFICIAL_HARMONIC
            || tefNote->combinationEffect() == EffectType::ARTIFICIAL_HARMONIC) {
            addHarmonicText(msNote, "A.H.");
        }
    }
}

// return all chords in the same staff as a given note
// ordered from lowest to highest track

static std::vector<Chord*> allChordsInStaff(const Note* const msNote)
{
    std::vector<Chord*> allChords;
    int staffIdx { msNote->track() / VOICES };
    int firstTrack { staffIdx* VOICES };
    Segment* segment { msNote->chord()->segment() };
    for (auto track = firstTrack; track < firstTrack + VOICES; ++track) {
        Element* element { segment->element(track) };
        if (element && element->isChord()) {
            Chord* chord { toChord(element) };
            allChords.push_back(chord);
        }
    }
    return allChords;
}

// arpeggios are down when they start at the note at the highest string
// (which has the lowest string number)

static bool isDown(const Note* const msNote)
{
    Note* noteOnHighestString { nullptr };
    for (const Chord* const chord : allChordsInStaff(msNote)) {
        for (Note* note : chord->notes()) {
            if (noteOnHighestString) {
                if (note->string() < noteOnHighestString->string()) {
                    noteOnHighestString = note;
                }
            } else {
                noteOnHighestString = note;
            }
        }
    }
    return msNote == noteOnHighestString;
}

static void addArpeggio(const Note* const msNote)
{
    std::vector<Chord*> allChords { allChordsInStaff(msNote) };
    if (allChords.empty()) {
        return;
    }
    Chord* firstChord { allChords.at(0) };
    if (firstChord->arpeggio()) {
        return;
    }

    Arpeggio* a = new Arpeggio(firstChord->score());
#if 0
    // No need to set track-based span:
    // in MuseScore Evolution span is staff-based
    // the TablEdit importer only generates single-staff parts
    int firstChordIdx { firstChord->track() };
    int lastChordIdx { allChords.at(allChords.size() - 1)->track() };
    int span { static_cast<int>(lastChordIdx - firstChordIdx + 1) };
    a->setSpan(span);
#endif
    a->setArpeggioType(isDown(msNote) ? ArpeggioType::DOWN : ArpeggioType::NORMAL);
    firstChord->add(a);
}
static void addSingleNoteEffects(Score* score, const std::map<const TefNote* const, Note*>& effectMap)
{
    for (const auto& effect : effectMap) {
        const TefNote* const tefNote { effect.first };
        Note* msNote { effect.second };
        const EffectType primary { tefNote->effect() };
        const EffectType combination { tefNote->combinationEffect() };
        //qDebug("note %p tick %d track %zu effect %d combination %d",
        //     msNote, msNote->tick().ticks(), msNote->track(), primary, combination);
        if (primary == EffectType::BRUSH
            || combination == EffectType::BRUSH
            || primary == EffectType::RASGUEADO
            || combination == EffectType::ROLL
            || primary == EffectType::ROLL_ARPEGGIO) {
            addArpeggio(msNote);
        }
        if (primary == EffectType::MUTED
            || primary == EffectType::DEAD_NOTE
            || combination == EffectType::DEAD_NOTE) {
            // do not distinguish between muted and dead note
            // current implementation results in "X" in both staves
            msNote->setHeadGroup(NoteHead::Group::HEAD_CROSS);
            //msNote->setDeadNote(true); // MuseScore Evolution apparently does not support this
        }
        if (primary == EffectType::RINGING_NOTE
            || combination == EffectType::RINGING_NOTE) {
            LetRing* lr = new LetRing(score);
            lr->setTrack(msNote->track());
            lr->setTrack2(msNote->track());
            lr->setTick(msNote->tick());
            lr->setTick2(msNote->tick() + 2 * msNote->chord()->ticks());
            score->addSpanner(lr);
        }
        if (primary == EffectType::STACCATO) {
            Chord* chord { toChord(msNote->parent()) };
            Articulation* na = new Articulation(score);
            const SymId articSym { SymId::articStaccatoAbove };
            na->setSymId(articSym);
            if (!chord->hasArticulation(na)) {
                chord->add(na);
            } else {
                delete na;
            }
        }
    }
}

void TablEdit::createEffects()
{
    addSingleNoteEffects(score, effectMap);
    addContinuousSlideHammerOn(score, effectMap);
    addHarmonics(effectMap);
}

void TablEdit::createLinkedTabs()
{
    constexpr size_t stavesInPart = 2;

    for (Part* part : score->parts()) {
        part->setStaves(static_cast<int>(stavesInPart));

        Staff* srcStaff = part->staff(0);
        Staff* dstStaff = part->staff(1);
        Excerpt::cloneStaff(srcStaff, dstStaff);

        static const std::vector<StaffTypes> types {
            StaffTypes::TAB_4SIMPLE,
            StaffTypes::TAB_5SIMPLE,
            StaffTypes::TAB_6SIMPLE,
            /* MuseScore Evolution does not support the following staff types
            StaffTypes::TAB_7SIMPLE,
            StaffTypes::TAB_8SIMPLE,
            StaffTypes::TAB_9SIMPLE,
            StaffTypes::TAB_10SIMPLE,
             */
        };

        Fraction fr = Fraction(0, 1);
        size_t lines = part->instrument()->stringData()->strings();
        // default to staff type TAB_6SIMPLE (seems to work OK for any line size)
        size_t index = (lines >= 4 && lines <= 6) ? lines - 4 : 2;

        dstStaff->setStaffType(fr, *StaffType::preset(types.at(index)));
        dstStaff->setLines(fr, static_cast<int>(lines));
    }
}

static Fraction reducedActualLength(const int actual, const int nominalDenominator)
{
    Fraction res { actual, 64 };
    while (res.denominator() >= 2 * nominalDenominator && res.numerator() % 2 == 0) {
        res.setNumerator(res.numerator() / 2);
        res.setDenominator(res.denominator() / 2);
    }
    //qDebug("actual %d nominalDenominator %d res %d/%d", actual, nominalDenominator, res.numerator(), res.denominator());
    return res;
}

void TablEdit::createMeasures(const MeasureHandler& measureHandler)
{
    int lastKey { 0 };               // safe default
    Fraction lastTimeSig { -1, -1 }; // impossible value
    Fraction tick { 0, 1 };
    for (size_t idx = 0; idx < tefMeasures.size(); ++idx) {
        TefMeasure& tefMeasure { tefMeasures.at(idx) };
        // create measure
        auto measure = new Measure(score);
        measure->setTick(tick);
        Fraction nominalLength{ tefMeasure.numerator, tefMeasure.denominator };
        Fraction actualLength{ reducedActualLength(measureHandler.actualSize(tefMeasures, idx), tefMeasure.denominator) };
        measure->setTimesig(nominalLength);
        measure->setTicks(actualLength);
        measure->setEndBarLineType(BarLineType::NORMAL, 0);
#if 0
        qDebug("measure %p tick %d/%d nominalLength %d/%d actualLength %d/%d",
             measure,
             tick.numerator(), tick.denominator(),
             nominalLength.numerator(), nominalLength.denominator(),
             actualLength.numerator(), actualLength.denominator()
             );
#endif
        score->measures()->add(measure);

        if (tick == Fraction { 0, 1 }) {
            auto s1 = measure->getSegment(SegmentType::KeySig, tick);
            for (int i = 0; i < static_cast<int>(tefInstruments.size()); ++i) {
                KeySig* keysig = new KeySig(score);
                keysig->setKey(Key(tefMeasure.key));
                keysig->setTrack(i * VOICES);
                s1->add(keysig);
            }
            lastKey = tefMeasure.key;

            auto s2 = measure->getSegment(SegmentType::TimeSig, tick);
            for (int i = 0; i < static_cast<int>(tefInstruments.size()); ++i) {
                TimeSig* timesig = new TimeSig(score);
                timesig->setSig(nominalLength);
                timesig->setTrack(i * VOICES);
                s2->add(timesig);
            }
            lastTimeSig = nominalLength;
            createTempo();
        } else {
            if (tefMeasure.key != lastKey) {
                auto s1 = measure->getSegment(SegmentType::KeySig, tick);
                for (int i = 0; i < static_cast<int>(tefInstruments.size()); ++i) {
                    KeySig* keysig = new KeySig(score);
                    keysig->setKey(Key(tefMeasure.key));
                    keysig->setTrack(i * VOICES);
                    s1->add(keysig);
                }
                lastKey = tefMeasure.key;
            }
            if (!nominalLength.identical(lastTimeSig)) {
                auto s2 = measure->getSegment(SegmentType::TimeSig, tick);
                for (int i = 0; i < static_cast<int>(tefInstruments.size()); ++i) {
                    TimeSig* timesig = new TimeSig(score);
                    timesig->setSig(nominalLength);
                    timesig->setTrack(i * VOICES);
                    s2->add(timesig);
                }
                lastTimeSig = nominalLength;
            }
        }

        tick += actualLength;
    }
    //score->setUpTempoMap();
    // todo score->tempomap()->setTempo(...) ???
}

void TablEdit::createNotesFrame()
{
    if (!tefHeader.notes.empty()) {
        TBox* tbox = new TBox(score);
        tbox->setTick(score->endTick());
        score->measures()->add(tbox);
        tbox->text()->setPlainText(QString::fromStdString(tefHeader.notes));
    }
}

void TablEdit::createParts()
{
    for (const auto& instrument : tefInstruments) {
        Part* part = new Part(score);
        score->appendPart(part);
        QString staffName { QString::fromStdString(instrument.name) };
        part->setPartName(staffName);
        part->setPlainLongName(staffName);

        StringData stringData;
        stringData.setFrets(25); // reasonable default (?)
        for (int i = 0; i < instrument.stringNumber; ++i) {
            int pitch = stringTuningToMidi(instrument.tuning.at(instrument.stringNumber - i - 1));
            // qDebug("pitch %d", pitch);
            instrString str { pitch };
            stringData.stringList().push_back(str);
        }
        part->instrument()->setStringData(stringData);

        part->setMidiProgram(instrument.midiVoice);
        part->setMidiChannel(instrument.midiBank);

        Staff* staff = new Staff(score);
        ClefTypeList clefTypeList { ClefType::G8_VB, ClefType::G8_VB };
        staff->setDefaultClefType(clefTypeList);

        staff->setPart(part);
        part->insertStaff(staff, 0);
        score->staves().append(staff);
    }
}

void TablEdit::createProperties()
{
    if (!tefHeader.title.empty()) {
        score->setMetaTag("workTitle", QString::fromStdString(tefHeader.title));
    }
    if (!tefHeader.subTitle.empty()) {
        score->setMetaTag("subtitle", QString::fromStdString(tefHeader.subTitle));
    }
    if (!tefHeader.comment.empty()) {
        score->setMetaTag("comment", QString::fromStdString(tefHeader.comment));
    }
    if (!tefHeader.internetLink.empty()) {
        score->setMetaTag("source", QString::fromStdString(tefHeader.internetLink));
    }
    if (!tefHeader.copyright.empty()) {
        score->setMetaTag("copyright", QString::fromStdString(tefHeader.copyright));
    }
}

// convert the reading list into repeat and (todo) codas, segnos and voltas

void TablEdit::createRepeats()
{
    //qDebug("reading list size %zu number of measures %zu", tefReadingList.size(), tefMeasures.size());
    if (tefMeasures.empty()) {
        qDebug("no measures");
        return;
    }

    ReadingList readingList;
    readingList.calculate(tefMeasures.size(), tefReadingList);
    Measure* m { score->firstMeasure() };
    for (size_t i = 0; i < tefMeasures.size(); ++i) {
        m->setRepeatStart(readingList.status().at(i).repeatStart);
        m->setRepeatEnd(readingList.status().at(i).repeatEnd);
        const int repeatCount { readingList.status().at(i).repeatCount };
        if (repeatCount > 2) {
            m->setRepeatCount(repeatCount);
            Segment* segment { m->getSegment(SegmentType::ChordRest, m->endTick()) };
            if (!segment) {
                qDebug("error: no segment");
                continue;
            }

            StaffText* staffText = new StaffText(score);
            QString text = QString("x%1").arg(repeatCount);
            staffText->setPlainText(text);
            staffText->setTrack(0);
            segment->add(staffText);
        }
        if (const std::optional<Ending>& ending = readingList.status().at(i).ending) {
            addVolta(score, m, ending.value());
        }
        m = m->nextMeasure();
    }
    if (readingList.status().back().barlineEnd) {
        Measure* m { score->crMeasure(tefMeasures.size() - 1) };
        m->setEndBarLineType(BarLineType::END, 0);
    }
}

//---------------------------------------------------------
//   fillGap
//---------------------------------------------------------

// Fill one gap (tstart - tend) in this track in this measure with rest(s).

static void fillGap(Measure* measure, int track, const Fraction& tstart, const Fraction& tend)
{
    Fraction ctick = tstart;
    Fraction restLen = tend - tstart;
    //qDebug("measure %p track %zu tstart %d tend %d restLen %d len",
    //     measure, track, tstart.ticks(), tend.ticks(), restLen.ticks());
    auto durList = toDurationList(restLen, true);
    //qDebug("durList.size %zu", durList.size());
    for (const auto& dur : durList) {
        //qDebug("type %d dots %d fraction %d/%d", dur.type(), dur.dots(), dur.fraction().numerator(), dur.fraction().denominator());
        Segment* s = measure->getSegment(SegmentType::ChordRest, ctick);
        addRest(s, track, dur, dur.fraction(), Qt::black, false);
        ctick += dur.fraction();
    }
}

//---------------------------------------------------------
//   fillGapsInFirstVoices
//---------------------------------------------------------

// Fill gaps in first voice of every staff in this measure for this part with rest(s).

static void fillGapsInFirstVoices(MasterScore* score)
{
    Q_ASSERT_X(score, "fillGapsInFirstVoices", "no score");

    for (int idx = 0; idx < score->nstaves(); ++idx) {
        for (Measure* measure = score->firstMeasure(); measure; measure = measure->nextMeasure()) {
            Fraction measTick     = measure->tick();
            Fraction measLen      = measure->ticks();
            Fraction nextMeasTick = measTick + measLen;
            //qDebug("measure %p idx %zu tick %d - %d (len %d)",
            //     measure, idx, measTick.ticks(), nextMeasTick.ticks(), measLen.ticks());
            int track = idx * VOICES;
            Fraction endOfLastCR = measTick;
            for (Segment* s = measure->first(); s; s = s->next()) {
                Element* el = s->element(track);
                if (el) {
                    if (s->isChordRestType()) {
                        ChordRest* cr  = static_cast<ChordRest*>(el);
                        Fraction crTick     = cr->tick();
                        Fraction crLen      = cr->globalTicks();
                        if (crTick > endOfLastCR) {
                            fillGap(measure, track, endOfLastCR, crTick);
                        }
                        endOfLastCR = crTick + crLen;
                    }
                }
            }
            if (nextMeasTick > endOfLastCR) {
                fillGap(measure, track, endOfLastCR, nextMeasTick);
            }
        }
    }
}

void TablEdit::createScore()
{
    MeasureHandler measureHandler;
    measureHandler.calculate(tefContents, tefMeasures);
    createProperties();
    createParts();
    createTitleFrame();
    createMeasures(measureHandler);
    createCapos();
    createNotesFrame();
    createContents(measureHandler);
    createEffects();
    fillGapsInFirstVoices(score);
    createRepeats();
    createTexts();
    createLinkedTabs();
}

void TablEdit::createTempo()
{
    Measure* measure = score->firstMeasure();
    Segment* segment = measure->getSegment(SegmentType::ChordRest, Fraction(0, 1));
    TempoText* tt = new TempoText(score);
    tt->setTempo(double(tefHeader.tempo) / 60.0);
    tt->setTrack(0);
    tt->setFollowText(true);
    QString tempoText = TempoText::duration2tempoTextString(TDuration::DurationType::V_QUARTER);
    tempoText += u" = ";
    tempoText += QString::number(tefHeader.tempo);
    tt->setXmlText(tempoText);
    segment->add(tt);
}

void TablEdit::createTexts()
{
    for (const auto& textMarker : tefTextMarkers) {
        // qDebug("position %d string %d text marker %d", textMarker.position, textMarker.string, textMarker.index);
        bool ok { true };
        const auto part = partIdx(textMarker.string, ok);
        if (!ok) {
            qDebug("error: invalid string %d", textMarker.string);
            continue;
        }
        const auto track = part * VOICES;
        // qDebug("part %zu track %zu", part, track);

        Fraction tick { textMarker.position, 64 }; // position is in 64th
        Measure* measure { score->tick2measure(tick) };
        if (!measure) {
            qDebug("error: no measure");
            continue;
        } else {
            // qDebug("measure %p", measure);
        }
        Segment* segment { measure->getSegment(SegmentType::ChordRest, tick) };
        if (!segment) {
            qDebug("error: no segment");
            continue;
        }

        StaffText* staffText = new StaffText(score);
        QString text { tefTexts.at(textMarker.index).c_str() };
        staffText->setPlainText(text);
        staffText->setTrack(track);
        segment->add(staffText);
    }
}

void TablEdit::createTitleFrame()
{
    VBox* vbox = new VBox(score);
    vbox->setTick(Fraction(0, 1));
    score->measures()->add(vbox);
    if (!tefHeader.title.empty()) {
        Text* s = new Text(score, Tid::TITLE);
        s->setPlainText(QString::fromStdString(tefHeader.title));
        vbox->add(s);
    }
    if (!tefHeader.subTitle.empty()) {
        Text* s = new Text(score, Tid::SUBTITLE);
        s->setPlainText(QString::fromStdString(tefHeader.subTitle));
        vbox->add(s);
    }
}

/*
 * encoding of note durations
 * 0 whole
 * 1 half dotted
 * 2 whole triplet
 * 3 half
 * 4 quarter dotted
 * 5 half triplet
 * 6 quarter
 * 7 eight dotted
 * 8 quarter triplet
 * ...
 * 18 1/64th note
 * 19 half double dotted
 * 22 quarter double dotted
 * 25 eighth double dotted
 * 28 16th double dotted
 */

// return TablEdit note length in 64th
// (including triplets rounded down to nearest note length)
// TODO: remove code duplication with voiceallocator.cpp durationToInt()

static int duration2length(const int duration)
{
    if (0 <= duration && duration <= 18) {
        // remove dot and triplet
        int noteType { 0 };
        int dotOrTriplet { duration % 3 };
        switch (dotOrTriplet) {
        case 0: noteType = duration / 3;
            break;
        case 1: noteType = (duration + 2) / 3;
            break;
        case 2: noteType = (duration - 2) / 3;
            break;
        default: qDebug("impossible value %d", dotOrTriplet);
        }
        switch (noteType) {
        case 0: return 64; // 1/1
        case 1: return 32; // 1/2
        case 2: return 16; // 1/4
        case 3: return 8;  // 1/8
        case 4: return 4;  // 1/16
        case 5: return 2;  // 1/32
        case 6: return 1;  // 1/64
        // as long as the if statement above is correct, this cannot actually happen
        default: qDebug("impossible value %d", dotOrTriplet);
        }
    } else {
        switch (duration) {
        case 19: return 32; // 1/2
        case 22: return 16; // 1/4
        case 25: return 8;  // 1/8
        case 28: return 4;  // 1/16
        default: qDebug("impossible value %d", duration);
        }
    }
    qDebug("invalid note duration %d", duration);
    return 0; // invalid (result is weird layout)
}

// return the number of dots
// TODO: remove code duplication with voiceallocator.cpp durationToInt()

static int duration2dots(const int duration)
{
    if (0 <= duration && duration <= 18 && (duration % 3) == 0) {
        return 0;
    } else if (0 <= duration && duration <= 18 && (duration % 3) == 1) {
        return 1;
    } else if (duration == 19 || duration == 22 || duration == 25 || duration == 28) {
        return 2;
    }
    qDebug("invalid note duration %d", duration);
    return 0; // invalid
}

// check if 3:2 tuplet

static bool duration2triplet(const int duration)
{
    if (0 <= duration && duration <= 18) {
        return duration % 3 == 2;
    } else {
        qDebug("invalid note duration %d", duration);
        return false; // invalid
    }
}

// Note: TablEdit seems to handle cases 1 and 3 as equivalent
// no sample files have been found that actually use case 1

Voice extractVoice(const uint8_t byte3)
{
    switch ((byte3 & 0x30) / 0x10) {
    case 0: return Voice::DEFAULT;
    case 1: return Voice::LOWER;
    case 2: return Voice::UPPER;
    case 3: return Voice::LOWER;
    default: return Voice::DEFAULT; // // should be unreachable
    }
}

void TablEdit::readTefContents()
{
    // calculate the total number of strings
    // instruments must have been read before reading contents
    if (tefInstruments.empty()) {
        qDebug("no instruments");
        return;
    }
    int totalNumberOfStrings { 0 };
    for (const auto& instrument : tefInstruments) {
        totalNumberOfStrings += instrument.stringNumber;
    }
    // qDebug("totalNumberOfStrings %d", totalNumberOfStrings);

    _file->seek(OFFSET_CONTENTS);
    uint32_t position = readUInt32();
    _file->seek(position);
    uint32_t offset = readUInt32();
    // qDebug("position %d offset %d", position, offset);
    while (offset != 0xFFFFFFFF) {
        uint8_t byte1 = readUInt8();
        uint8_t byte2 = readUInt8();
        uint8_t byte3 = readUInt8();
        uint8_t byte4 = readUInt8();
        uint8_t byte5 = readUInt8();
        /* uint8_t byte6 = */ readUInt8();
        uint8_t byte7 = readUInt8();
        /* uint8_t byte8 = */ readUInt8();
        TefNote note;
        note.position = (offset >> 3) / totalNumberOfStrings;
        const auto noteRestMarker = byte1 & 0x3F;
        if (noteRestMarker < 0x33) {
            note.string = ((offset >> 3) % totalNumberOfStrings) + 1;
            note.fret = noteRestMarker - 1;
        } else if (noteRestMarker == 0x33) {
            note.string = ((offset >> 3) % totalNumberOfStrings) + 1;
            note.rest = true;
        } else {
            // not a note or rest
            //qDebug("marker %d duration %d length %d dots %d", noteRestMarker, note.duration, note.length, note.dots);
        }
        if (noteRestMarker <= 0x33) {
            note.duration = byte2 & 0x1F;
            note.length = duration2length(note.duration);
            note.dots = duration2dots(note.duration);
            note.triplet = duration2triplet(note.duration);
            note.voice = extractVoice(byte3);
            note.tie = (byte2 / 0x20) == 7;
            if (byte1 & 0x40) {
                note.graceEffect = byte4 / 0x20;
                note.graceFret = byte4 & 0x1F;
                note.hasGrace = true;
                //qDebug("graceEffect %d graceFret %d", note.graceEffect, note.graceFret);
            }
            note.fingeringLH = (byte7 & 0x1F) % 6;
            note.fingeringRH = (byte7 & 0x1F) / 6;
            //qDebug("fingeringLH %d fingeringRH %d", note.fingeringLH, note.fingeringRH);
            note.simpleEffect = byte3 & 0x0F;
            note.complexEffect = byte5;
            //qDebug("simpleEffect %d complexEffect %d", note.simpleEffect, note.complexEffect);
            tefContents.push_back(note);
        } else if (noteRestMarker == 0x39) {
            TefTextMarker tefTextMarker;
            tefTextMarker.position = (offset >> 3) / totalNumberOfStrings;
            tefTextMarker.string = ((offset >> 3) % totalNumberOfStrings) + 1;
            tefTextMarker.index = static_cast<int>((byte3 << 8) + byte2);
            // qDebug("text marker %d", tefTextMarker.index);
            tefTextMarkers.push_back(tefTextMarker);
        } else if (noteRestMarker == 0x3D) {
            //qDebug("connection");
        } else {
            qDebug("not supported %d", noteRestMarker);
        }
        offset = readUInt32();
    }
}

// stringNumber must be in the range 1..12
// the first stringNumber entries in the tuning table must be non-zero
// the remaining entries in the tuning table must be zero

void TablEdit::readTefInstruments()
{
    _file->seek(OFFSET_INSTRUMENTS);
    uint32_t position = readUInt32();
    _file->seek(position);
    /* uint16_t structSize = */ readUInt16();
    uint16_t numberOfInstruments = readUInt16();
    //uint32_t zero = readUInt16();
    // qDebug("structSize %d numberOfInstruments %d", structSize, numberOfInstruments);
    for (uint16_t i = 0; i < numberOfInstruments; ++i) {
        TefInstrument instrument;
        instrument.stringNumber = readUInt16();
        if (instrument.stringNumber == 0 || instrument.stringNumber > 12) {
            qDebug("invalid number of strings %d", instrument.stringNumber);
            // TODO: report fatal error
        }
        instrument.firstString = readUInt16();
        instrument.available16U = readUInt16();
        instrument.verticalSpacing = readUInt16();
        instrument.midiVoice = readUInt8();
        instrument.midiBank = readUInt8();
        instrument.nBanjo5 = readUInt8();
        instrument.uSpec = readUInt8();
        instrument.nCapo = readUInt16();
        instrument.fMiddleC = readUInt8();
        instrument.fClef = readUInt8();
        instrument.output = readUInt16();
        instrument.options = readUInt16();
        for (uint16_t j = 0; j < 12; ++j) {
            int n = readUInt8();
            n += instrument.nCapo;
            instrument.tuning[j] = n;
        }
        // check if the first zero tuning value is in the expected location
        auto index = std::find(instrument.tuning.begin(), instrument.tuning.end(), 0);
        auto location = std::distance(instrument.tuning.begin(), index);
        if (location < instrument.stringNumber) {
            qDebug("unexpected zero value in tuning table for string %ld", location + 1);
            // TODO: report fatal error
        }
        // name is a zero-terminated utf8 string
        bool atEnd = false;
        for (uint16_t j = 0; j < 36; ++j) {
            auto c = readUInt8();
            if (c == 0) {
                // stop appending, but continue reading
                atEnd = true;
            }
            if (0x20 <= c && c <= 0x7E && !atEnd) {
                instrument.name += static_cast<char>(c);
            }
        }
        tefInstruments.push_back(instrument);
    }
}

void TablEdit::readTefMeasures()
{
    _file->seek(OFFSET_MEASURES);
    uint32_t position = readUInt32();
    _file->seek(position);
    /* uint16_t structSize = */ readUInt16();
    uint16_t numberOfMeasures = readUInt16();
    /* uint32_t zero = */ readUInt32();
    for (uint16_t i = 0; i < numberOfMeasures; ++i) {
        TefMeasure measure;
        measure.flag = readUInt8();
        measure.isPickup = measure.flag & 0x08;
        /* uint8_t uTmp = */ readUInt8();
        measure.key = readInt8();
        measure.size = readUInt8();
        measure.denominator = readUInt8();
        measure.numerator = readUInt8();
        /* uint16_t margins = */ readUInt16();
        // In malformed measures, replace missing denominator
        // and numerator by plausible defaults.
        // Removing these measures would lead to data loss
        // and require a more complex interaction with
        // the measure handler.
        // As no instances of malformed measures have been
        // seen in real TablEdit files, a more structural
        // solution seems a waste of effort.
        if (measure.denominator == 0) {
            qDebug("measure %d: invalid denominator (%d)", i + 1, measure.denominator);
            measure.denominator = 4;
        }
        if (measure.numerator == 0) {
            qDebug("measure %d: invalid numerator (%d)", i + 1, measure.numerator);
            measure.numerator = 4;
        }
        if (measure.size != (64 * measure.numerator / measure.denominator)) {
            qDebug("measure %d: invalid size (%d)", i + 1, measure.size);
            // no need to correct measure size, it is not used
        }
        tefMeasures.push_back(measure);
    }
}

void TablEdit::readTefReadingList()
{
    _file->seek(OFFSET_READINGLIST);
    uint32_t position = readUInt32();
    if (!position) {
        return;
    }

    _file->seek(position);
    uint16_t structSize = readUInt16();
    uint16_t numberOfItems = readUInt16();
    for (uint16_t i = 0; i < numberOfItems; ++i) {
        TefReadingListItem item;
        item.firstMeasure = readUInt16();
        item.lastMeasure = readUInt16();
        // skip the label
        for (uint16_t j = 4; j < structSize; ++j) {
            readUInt8();
        }
        // filter out invalid reading list items
        if (1 <= item.firstMeasure
                && item.firstMeasure <= item.lastMeasure
                && item.lastMeasure <= static_cast<int>(tefMeasures.size())) {
            tefReadingList.push_back(item);
        }
        else {
            qDebug("ignoring invalid reading list item (firstMeasure=%d lastMeasure=%d #measures=%ld)",
                   item.firstMeasure, item.lastMeasure, tefMeasures.size());
        }
    }
}

void TablEdit::readTefTexts()
{
    _file->seek(OFFSET_TEXTS);
    uint32_t position = readUInt32();
    if (!position) {
        return;
    }

    _file->seek(position);
    uint16_t numberOfTexts = readUInt16();
    for (uint16_t i = 0; i < numberOfTexts; ++i) {
        std::string text { readUtf8Text() };
        // qDebug("i %d text '%s'", i, text.c_str());
        tefTexts.push_back(text);
    }
}

void TablEdit::readTefHeader()
{
    readUInt16(); // skip private01
    tefHeader.version = readUInt16();
    tefHeader.subVersion = readUInt16();
    tefHeader.tempo = readUInt16();
    tefHeader.chorus = readUInt16();
    tefHeader.reverb = readUInt16();
    readUInt16(); // todo syncope (is signed)
    readUInt16(); // skip private02
    tefHeader.securityCode = readUInt32();
    tefHeader.securityFlags = readUInt32();
    _file->seek(OFFSET_TBED);
    tefHeader.tbed = readUInt32();
    readUInt32(); // skip contents
    auto titlePtr = readUInt32();
    // qDebug("titlePtr %d", titlePtr);
    _file->seek(titlePtr);
    tefHeader.title = readUtf8TextIndirect(OFFSET_TITLE);
    tefHeader.subTitle = readUtf8TextIndirect(OFFSET_SUBTITLE);
    tefHeader.comment = readUtf8TextIndirect(OFFSET_COMMENT);
    tefHeader.notes = readUtf8TextIndirect(OFFSET_NOTES);
    tefHeader.internetLink = readUtf8TextIndirect(OFFSET_INTERNETLINK);
    tefHeader.copyright = readUtf8TextIndirect(OFFSET_COPYRIGHT);
    _file->seek(OFFSET_OLDNUM);
    tefHeader.wOldNum = readUInt16();
    tefHeader.wFormat = readUInt16();
}

//---------------------------------------------------------
//   import
//
//   see src/importexport/guitarpro/internal/importgtp.cpp createLinkedTabs()
//   for linked staves
//---------------------------------------------------------

Score::FileError TablEdit::import()
{
    readTefHeader();
#if 0
    qDebug() << "version " << Qt::hex << tefHeader.version << " subversion " << tefHeader.subVersion;
    qDebug("tempo %d chorus %d reverb %d", tefHeader.tempo, tefHeader.chorus, tefHeader.reverb);
    qDebug("securityCode %d securityFlags %d", tefHeader.securityCode, tefHeader.securityFlags);
    qDebug("title '%s'", tefHeader.title.c_str());
    qDebug("subTitle '%s'", tefHeader.subTitle.c_str());
    qDebug("comment '%s'", tefHeader.comment.c_str());
    qDebug("notes '%s'", tefHeader.notes.c_str());
    qDebug("internetLink '%s'", tefHeader.internetLink.c_str());
    qDebug("copyright '%s'", tefHeader.copyright.c_str());
    qDebug() << Qt::hex << "tbed " << tefHeader.tbed << " wOldNum " << tefHeader.wOldNum << " wFormat " << tefHeader.wFormat;
#endif
    if ((tefHeader.wFormat >> 8) < 10) {
        return Score::FileError::FILE_BAD_FORMAT;
        //return Err::FileTooOld; // TODO: message is too specific for MuseScore format
    }
    if ((tefHeader.wFormat >> 8) > 10) {
        return Score::FileError::FILE_BAD_FORMAT;
        //return Err::FileTooNew;
    }
    if (tefHeader.securityCode != 0) {
        return Score::FileError::FILE_BAD_FORMAT; // todo "file is protected" message ?
    }
    readTefTexts();
    readTefMeasures();
    readTefInstruments();
    readTefReadingList();
    readTefContents();
#if 0
    for (const auto& text : tefTexts) {
        qDebug("text: '%s'", text.c_str());
    }
    for (const auto& measure : tefMeasures) {
        qDebug("measure: flag %d key %d size %d numerator %d denominator %d",
               measure.flag, measure.key, measure.size, measure.numerator, measure.denominator);
    }
    for (const auto& instrument : tefInstruments) {
        qDebug("instrument: stringNumber %d firstString %d midiVoice %d midiBank %d",
               instrument.stringNumber, instrument.firstString, instrument.midiVoice, instrument.midiBank);
    }
    for (const auto& item : tefReadingList) {
        qDebug("reading list item: firstMeasure %d lastMeasure %d", item.firstMeasure, item.lastMeasure);
    }
    for (const auto& note : tefContents) {
        qDebug("note/rest: position %d rest %d string %d fret %d duration %d length %d dots %d tie %d triplet %d voice %d",
               note.position, note.rest, note.string, note.fret,
               note.duration, note.length, note.dots,
               note.tie, note.triplet, static_cast<int>(note.voice));
    }
    for (const auto& textMarker : tefTextMarkers) {
        qDebug("text marker: position %d string %d text marker %d", textMarker.position, textMarker.string, textMarker.index);
    }
#endif
    createScore();
    return Score::FileError::FILE_NO_ERROR;
}
} // namespace tabledit
