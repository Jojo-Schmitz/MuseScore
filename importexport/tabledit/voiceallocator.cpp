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

#include "importtef.h"
#include "note.h"
#include "voiceallocator.h"
//#include "engraving/dom/mscore.h"

namespace tabledit {
bool VoiceAllocator::canAddTefNoteToVoice(const TefNote* const note, const int voice)
{
    // is there room after the previous note ?
    if (stopPosition(voice) <= note->position) {
        // qDebug("add string %d fret %d to voice %d", note->string, note->fret, voice);
        return true;
    }
    // can the note go into a chord ?
    const auto notePlaying = notesPlaying.at(voice);
    if (notePlaying
        && !notePlaying->rest
        && !note->rest
        && notePlaying->position == note->position
        && notePlaying->duration == note->duration) {
        // qDebug("add string %d fret %d to voice %d as chord", note->string, note->fret, voice);
        return true;
    }
    return false;
}

int VoiceAllocator::findFirstPossibleVoice(const TefNote* const note, const std::array<int, 4> voices)
{
    for (const auto v : voices) {
        if (canAddTefNoteToVoice(note, v)) {
            return v;
        }
    }
    return -1;
}

int VoiceAllocator::stopPosition(const size_t voice)
{
    if (VOICES <= voice) {
        qDebug("incorrect voice %zu", voice);
        return -1;
    }

    const auto note = notesPlaying.at(voice);
    if (note) {
        return note->position + durationToInt(note->duration);
    }
    return 0;
}

void VoiceAllocator::appendNoteToVoice(const TefNote* const note, int voice)
{
    // qDebug("position %d string %d fret %d voice %d", note->position, note->string, note->fret, voice);
    const auto nChords { voiceContents[voice].size() };
    // qDebug("voice %d nChords %zu", voice, nChords);
    if (nChords == 0) {
        // qDebug("create first chord");
        std::vector<const TefNote*> chord;
        chord.push_back(note);
        voiceContents[voice].push_back(chord);
    } else {
        const auto position { voiceContents[voice].at(nChords - 1).at(0)->position };
        // qDebug("chord %zu position %d", nChords - 1, position);
        if (position == note->position) {
            // qDebug("add to last chord");
            voiceContents[voice].at(nChords - 1).push_back(note);
        } else {
            // qDebug("create next chord at position %d", note->position);
            std::vector<const TefNote*> chord;
            chord.push_back(note);
            voiceContents[voice].push_back(chord);
        }
    }
    // qDebug("done");
}

// debug: dump voices

void VoiceAllocator::dump()
{
#ifdef TEF_DEBUG
    for (size_t i = 0; i < VOICES; ++i) {
        qDebug("- voice %zu", i);
        for (size_t j = 0; j < voiceContents.at(i).size(); ++j) {
            qDebug("  - chord %zu", j);
            for (const auto note : voiceContents.at(i).at(j)) {
                qDebug("    - position %d string %d fret %d", note->position, note->string, note->fret);
            }
        }
    }
#endif
}

void VoiceAllocator::allocateVoice(const TefNote* const note, int voice)
{
    if (voice >= 0) {
        // do actual allocation
        // note chord info is lost
        if (allocations.count(note) == 0) {
            allocations[note] = voice;
            notesPlaying[voice] = note;
            appendNoteToVoice(note, voice);
        } else {
            qDebug("duplicate note allocation");
        }
    } else {
        qDebug("cannot add string %d fret %d to voice %d", note->string, note->fret, voice);
    }
}

void VoiceAllocator::addColumn(const std::vector<const TefNote*>& column)
{
    if (column.empty()) {
        return;
    }

    // first add the highest note to voice 0
    addNote(column.at(0), true);
    if (column.size() >= 2) {
        // then add the lowest note to voice 1
        addNote(column.at(column.size() - 1), false);
        // finally add the remaining notes where possible
        for (unsigned int i = 1; i < column.size() - 1; ++i) {
            addNote(column.at(i), true);
        }
    }
}

void VoiceAllocator::addNote(const TefNote* const note, const bool preferVoice0)
{
    int voice { -1 };
    // qDebug("note position %d voice %d", note->position, static_cast<int>(note->voice));
    if (note->voice == Voice::UPPER) {
        voice = findFirstPossibleVoice(note, { 0, 2, 3, 1 });
    } else if (note->voice == Voice::LOWER) {
        voice = findFirstPossibleVoice(note, { 1, 2, 3, 0 });
    } else {
        if (preferVoice0) {
            voice = findFirstPossibleVoice(note, { 0, 1, 2, 3 });
        } else {
            voice = findFirstPossibleVoice(note, { 1, 0, 2, 3 });
        }
    }
    allocateVoice(note, voice);
}

int VoiceAllocator::voice(const TefNote* const note)
{
    int res { -1 }; // TODO -1 ?
    if (allocations.count(note) > 0) {
        res = allocations[note];
    } else {
        qDebug("no voice allocated for note %p", note);
    }

    // qDebug("note %p voice %d res %d", note, static_cast<int>(note->voice), res);
    return res;
}
} // namespace tabledit
