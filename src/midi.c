/*
SDLPoP, a port/conversion of the DOS game Prince of Persia.
Copyright (C) 2013-2025  Dávid Nagy

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.

The authors of this program may be contacted at https://forum.princed.org

DESCRIPTION:
    MIDI playback routines for SDLPoP.

CREDITS:
    The OPL integration code is based in part on Chocolate Doom's MIDI interface, by Simon Howard (GPLv2-licensed).
    Uses the Nuked OPL3 emulator by Alexey Khokholov (GPLv2-licensed).
    MIDI playback code also published as standalone playback program 'popmidi' by Falcury (GPLv3)
*/

#include "common.h"
#include "opl3.h"
#include "mt32synth.h"
#include "math.h"
#include <limits.h>

#define MAX_MIDI_CHANNELS 16
#define MAX_OPL_VOICES 18

// OPL3 supports more channels (voices) than OPL2: you could increase the number of used voices (try it!)
// However, released notes can linger longer, so for some tracks it will sound too 'washed out'.
// For example, listen to these sounds with 18 voices enabled:
// * The potion music in Potion1.mff and Potion2.mff
// * The hourglass summoning sound in Jaffar.mff
#define NUM_OPL_VOICES 9

extern short midi_playing; // seg009.c
extern SDL_AudioSpec* digi_audiospec; // seg009.c
extern SDL_AudioStream* digi_audio_stream; // seg009.c
extern int digi_unavailable; // seg009.c

static opl3_chip opl_chip;
static void* instruments_data;
static instrument_type* instruments;
static int num_instruments;
static byte voice_note[MAX_OPL_VOICES];
static int voice_instrument[MAX_OPL_VOICES];
static int voice_channel[MAX_OPL_VOICES];
static int channel_instrument[MAX_MIDI_CHANNELS];
static int last_used_voice;
static int num_midi_tracks;
static parsed_midi_type parsed_midi;
static midi_track_type* midi_tracks;
static int64_t midi_current_pos; // in MIDI ticks
static float midi_current_pos_fract_part; // partial ticks after the decimal point
static int ticks_to_next_pause; // in MIDI ticks
static dword us_per_beat;
static dword ticks_per_beat;
static int mixing_freq;
static sbyte midi_semitones_higher;
static word opl_enabled_channels;
static float current_midi_tempo_modifier;

static int mt32_ok = 0; // 1 = MT-32 emulator; 0 - fall back to OPL
static bool mt32_note_held[MAX_MIDI_CHANNELS][128]; // notes sounding on the MT-32, by channel
static int mt32_tail_frames = 0; // frames the MT-32 is still rendered for, after a song ends or is stopped
static bool mt32_tail_fading = false; // the tail has become quiet and is being faded out
static int mt32_tail_fade_left = 0; // frames of that fade still to go; after them the tail is unheard
static int mt32_tail_window_frames = 0; // frames of the tail measured since its loudness was last judged
static int mt32_tail_window_peak = 0; // the loudest sample among them

#define MT32_TAIL_SECONDS 6 // longest the emulator is given to finish with the last notes
#define MT32_TAIL_QUIET_LEVEL 400 // a tail below this (of 32767) is only a slight reverb
#define MT32_TAIL_WINDOW_MS 20 // how long a stretch of the tail is judged at a time
#define MT32_TAIL_FADE_MS 150 // how quickly a quiet tail is faded out
#define MT32_RUN_AHEAD_MS 3 // processor time per audio call spent running the unheard emulator ahead
#define MT32_RUN_AHEAD_FRAMES 512 // frames rendered at a time while doing so

// Tempo adjustments for specific songs:
// * PV scene, with 'Story 3 Jaffar enters':
//   Speed must be exactly right, otherwise it will not line up with the flashing animation in the cutscene.
//   The 'Jaffar enters' song has tempo 705882 (maybe this tempo was carefully fine-tuned)?
// * Intro music: playback speed must match the title appearances/transitions.
const float midi_tempo_modifiers[58] = {
	[sound_53_story_3_Jaffar_comes] = -0.03f, // 3% speedup
	[sound_54_intro_music] = 0.03f, // 3% slowdown
};

// The hardcoded instrument is used as a fallback, if instrument data is not available for some reason.
static instrument_type hardcoded_instrument = {
	0x13, 0x09, 0x04, {{0x02, 0x8D, 0xD7, 0x37, 0x00}, {0x03, 0x03, 0xF5, 0x18, 0x00}}, 0x00, {0x00, 0x00},
};

// Read a variable length integer (max 4 bytes), not reading past end.
static dword midi_read_variable_length(byte** buffer_position, const byte* end) {
	dword result = 0;
	byte* pos = *buffer_position;
	int i;
	for (i = 0; i < 4 && pos + i < end; ++i) {
		result = (result << 7) | (pos[i] & 0x7F);
		if ((pos[i] & 0x80) == 0) break; // The most significant bit being 0 means that this is the last u8.
	}
	*buffer_position += i + 1; // Advance the pointer, so we know where the next field starts.
	return result;
}

void free_parsed_midi(parsed_midi_type* parsed_midi) {
	for (int i = 0; i < parsed_midi->num_tracks; ++i) {
		free(parsed_midi->tracks[i].events);
	}
	free(parsed_midi->tracks);
	memset(parsed_midi, 0, sizeof(*parsed_midi));
}

bool parse_midi(midi_raw_chunk_type* midi, parsed_midi_type* parsed_midi) {
	parsed_midi->ticks_per_beat = 24;
	if (memcmp(midi->chunk_type, "MThd", 4) != 0) {
		printf("Warning: Tried to play a midi sound without the 'MThd' chunk header.\n");
		return 0;
	}
	if (SDL_Swap32BE(midi->chunk_length) != 6) {
		printf("Warning: Midi file with an invalid header length (expected 6, is %d)\n",
		       SDL_Swap32BE(midi->chunk_length));
		return 0;
	}
	word midi_format = SDL_Swap16BE(midi->header.format);
	if (midi_format >= 2) {
		printf("Warning: Unsupported midi format %d (only type 0 or 1 files are supported)\n", midi_format);
		return 0;
	}
	word num_tracks = SDL_Swap16BE(midi->header.num_tracks);
	if (num_tracks < 1) {
		printf("Warning: Midi sound does not have any tracks.\n");
		return 0;
	}
	int division = SDL_Swap16BE(midi->header.time_division);
	if (division < 0) {
		division = (-(division / 256)) * (division & 0xFF); // Translate time delta from the alternative SMTPE format.
	}
	parsed_midi->ticks_per_beat = division;

	parsed_midi->tracks = calloc(1, num_tracks * sizeof(midi_track_type));
	if (parsed_midi->tracks == NULL) {
		printf("Warning: could not allocate memory for midi tracks.\n");
		parsed_midi->num_tracks = 0;
		return 0;
	}
	parsed_midi->num_tracks = num_tracks;
	midi_raw_chunk_type* next_track_chunk = (midi_raw_chunk_type*) midi->header.tracks; // The first track chunk starts after the header chunk.
	byte last_event_type = 0;
	int track_index;
	for (track_index = 0; track_index < num_tracks; ++track_index) {
		midi_raw_chunk_type* track_chunk = next_track_chunk;
		if (memcmp(track_chunk->chunk_type, "MTrk", 4) != 0) {
			printf("Warning: midi track without 'MTrk' chunk header.\n");
			free_parsed_midi(parsed_midi);
			return 0;
		}
		next_track_chunk = (midi_raw_chunk_type*) (track_chunk->data + (dword) SDL_Swap32BE(track_chunk->chunk_length));
		// midi_chunks_fit() has checked that every track lies inside the resource; no read goes past its track.
		const byte* track_end = (const byte*) next_track_chunk;
		midi_track_type* track = &parsed_midi->tracks[track_index];
		byte* buffer_position = track_chunk->data;
		for (;;) {
			++track->num_events;
			void* new_track_events = realloc(track->events, track->num_events * sizeof(midi_event_type));
			if (new_track_events == NULL) {
				printf("parse_midi: realloc failed!");
				quit(1);
			}
			track->events = new_track_events;

			midi_event_type* event = &track->events[track->num_events - 1];
			event->delta_time = midi_read_variable_length(&buffer_position, track_end);
			if (buffer_position >= track_end) goto malformed;
			event->event_type = *buffer_position;
			if (event->event_type & 0x80) {
				if (event->event_type < 0xF8) last_event_type = event->event_type;
				++buffer_position;
			} else {
				event->event_type = last_event_type; // Implicit use of the previous event type.
			}
			// Determine the event type and parse the event.
			int num_channel_event_params = 1;
			switch (event->event_type & 0xF0) {
				case 0x80: // note off
				case 0x90: // note on
				case 0xA0: // aftertouch
				case 0xB0: // controller
				case 0xE0: // pitch bend
					num_channel_event_params = 2; //fallthrough
				case 0xC0: // program change
				case 0xD0: { // channel aftertouch
					// Read the channel event.
					if (track_end - buffer_position < num_channel_event_params) goto malformed;
					event->channel.channel = event->event_type & 0x0F;
					event->event_type &= 0xF0;
					event->channel.param1 = *buffer_position++;
					if (num_channel_event_params == 2) {
						event->channel.param2 = *buffer_position++;
					}
				}
				break;
				default:
					// Not a channel event.
					switch (event->event_type) {
						case 0xF0: // SysEx
						case 0xF7: // SysEx split
							// Read SysEx event
							event->sysex.length = midi_read_variable_length(&buffer_position, track_end);
							if (buffer_position > track_end || event->sysex.length > (dword)(track_end - buffer_position)) goto malformed;
							event->sysex.data = buffer_position;
							buffer_position += event->sysex.length;
							break;
						case 0xFF: // Meta event
							if (buffer_position >= track_end) goto malformed;
							event->meta.type = *buffer_position++;
							event->meta.length = midi_read_variable_length(&buffer_position, track_end);
							if (buffer_position > track_end || event->meta.length > (dword)(track_end - buffer_position)) goto malformed;
							event->meta.data = buffer_position;
							buffer_position += event->meta.length;
							break;
						default:
							printf("Warning: unknown midi event type 0x%02x (track %d, event %d)\n",
							       event->event_type, track_index, track->num_events - 1);
							free_parsed_midi(parsed_midi);
							return 0;
					}
			}
			if (event->event_type == 0xFF /* meta event */ && event->meta.type == 0x2F /* end of track */) {
				break;
			}
			if (buffer_position >= track_end) goto malformed;

		}

	}

//	printf("Midi file looks good...\n");
	return 1;

malformed:
	printf("Error parsing MIDI events (track %d)\n", track_index);
	free_parsed_midi(parsed_midi);
	return 0;
}

#if 0
void print_midi_event(int track_index, int event_index, midi_event_type* event) {
	printf("Track %d Event %3d (dt=%4d): ", track_index, event_index, event->delta_time);
	switch (event->event_type) {
		default:
			printf("unknown type (%x)", event->event_type);
			break;
		case 0x80: // note off
			printf("noteoff: ch %d, par %02x|%02x", event->channel.channel, event->channel.param1, event->channel.param2);
			break;
		case 0x90: // note on
			printf("noteon: ch %d, par %02x|%02x", event->channel.channel, event->channel.param1, event->channel.param2);
			{
				float octaves_from_A4 = ((int)event->channel.param1 - 69) / 12.0f;
				float frequency = powf(2.0f,  octaves_from_A4) * 440.0f;
				float f_number_float = frequency * (float)(1 << 20) / 49716.0f;
				int b = (int)(log2f(f_number_float) - 9) & 7;
				int f = ((int)f_number_float >> b) & 1023;
				printf(", freq = %.1f Hz, F=%d, b=%d", frequency, f, b);
			}
			break;
		case 0xA0: // aftertouch
			printf("aftertouch: ch %d, par %x|%x", event->channel.channel, event->channel.param1, event->channel.param2);
			break;
		case 0xB0: // controller
			printf("controller: ch %d, par %x|%x", event->channel.channel, event->channel.param1, event->channel.param2);
			break;
		case 0xE0: // pitch bend
			printf("pitch bend: ch %d, par %x|%x", event->channel.channel, event->channel.param1, event->channel.param2);
			break;
		case 0xC0: // program change
			printf("program change: ch %d, par %x", event->channel.channel, event->channel.param1);
			break;
		case 0xD0:
			printf("channel aftertouch: ch %d, par %x", event->channel.channel, event->channel.param1);
			break;
		case 0xF0: // SysEx
			printf("sysex event (length=%d): ", event->sysex.length);
			for (int i = 0; i < event->sysex.length; ++i) {
				printf("%02x ", event->sysex.data[i]);
			}
			break;
		case 0xF7: // SysEx split
			printf("sysex split event");
			// Read SysEx event
			break;
		case 0xFF: // Meta event
			printf("meta: %02x (length=%d): ", event->meta.type, event->meta.length);
			switch(event->meta.type) {
				default:
					printf("unknown type");
					break;
				case 0:
					printf("sequence number");
					break;
				case 1:
					printf("text event");
					break;
				case 2:
					printf("copyright notice");
					break;
				case 3:
					printf("sequence/track name: ");
					{
						char* text = malloc(event->meta.length + 1);
						memcpy(text, event->meta.data, event->meta.length);
						text[event->meta.length] = '\0';
						printf("%s", text);
						free(text);
					}
					break;
				case 4:
					printf("instrument name");
					break;
				case 0x51:
					printf("set tempo: ");
					{
						byte* data = event->meta.data;
						int new_tempo = (data[0] << 16) | (data[1] << 8) | (data[2]);
						printf("set tempo: %d", new_tempo);
					}
					break;
				case 0x54:
					printf("SMTPE offset: ");
					for (int i = 0; i < event->meta.length; ++i) {
						printf("%02x ", event->meta.data[i]);
					}
					break;
				case 0x58:
					printf("time signature: ");
					for (int i = 0; i < event->meta.length; ++i) {
						printf("%02x ", event->meta.data[i]);
					}
					break;
				case 0x2F:
					printf("end of track");
					break;
			}
			break;

	}
	putchar('\n');
}
#endif

static byte opl_cached_regs[512];

static void opl_reset(int freq) {
	OPL3_Reset(&opl_chip, freq);
	memset(opl_cached_regs, 0, sizeof(opl_cached_regs));
}

static void opl_write_reg(word reg, byte value) {
	OPL3_WriteReg(&opl_chip, reg, value);
	opl_cached_regs[reg] = value;
}

static void opl_write_reg_masked(word reg, byte value, byte mask) {
	byte cached = opl_cached_regs[reg] & ~mask;
	value = cached | (value & mask);
	opl_write_reg(reg, value);
}


// Reference: https://www.fit.vutbr.cz/~arnost/opl/opl3.html#appendixA
//static u8 adlib_op[] = {0, 1, 2, 8, 9, 10, 16, 17, 18};
static byte sbpro_op[] = { 0,  1,  2,   6,  7,  8,  12, 13, 14, 18, 19, 20,  24, 25, 26,  30, 31, 32};

static word reg_pair_offsets[] = {0x000, 0x001, 0x002, 0x003, 0x004, 0x005,
                                  0x008, 0x009, 0x00A, 0x00B, 0x00C, 0x00D,
                                  0x010, 0x011, 0x012, 0x013, 0x014, 0x015,
                                  0x100, 0x101, 0x102, 0x103, 0x104, 0x105,
                                  0x108, 0x109, 0x10A, 0x10B, 0x10C, 0x10D,
                                  0x110, 0x111, 0x112, 0x113, 0x114, 0x115
                                 };

static word reg_single_offsets[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 0x100, 0x101, 0x102, 0x103, 0x104, 0x105, 0x106, 0x107, 0x108};

static word opl_reg_pair_offset(byte voice, byte op) {
	word reg_offset = reg_pair_offsets[sbpro_op[voice]];
	if (op == 1) reg_offset += 3;
	return reg_offset;
}

static void opl_write_instrument(instrument_type* instrument, byte voice) {
	opl_write_reg(0xC0 + reg_single_offsets[voice], instrument->FB_conn | 0x30 /* OPL3: L+R speaker enable */);
	for (byte operator_index = 0; operator_index < 2; ++operator_index) {
		operator_type* operator = &instrument->operators[operator_index];
		word op_reg = opl_reg_pair_offset(voice, operator_index);
		opl_write_reg(0x20 + op_reg, operator->mul);
		opl_write_reg(0x40 + op_reg, operator->ksl_tl);
		opl_write_reg(0x60 + op_reg, operator->a_d);
		opl_write_reg(0x80 + op_reg, operator->s_r);
		opl_write_reg(0xE0 + op_reg, operator->waveform);
	}
}


static void midi_note_off(midi_event_type* event) {
	byte note = event->channel.param1;
	byte channel = event->channel.channel;

	if (mt32_ok) {
		mt32_note_held[channel][note & 0x7F] = false;
		mt32synth_send_message(0x80 | channel, note, 0);
		return;
	}

	for (int voice = 0; voice < NUM_OPL_VOICES; ++voice) {
		if (voice_channel[voice] == channel && voice_note[voice] == note) {
			opl_write_reg_masked(0xB0 + reg_single_offsets[voice], 0, 0x20); // release key
			voice_note[voice] = 0; // This voice is now free to be re-used.
			break;
		}
	}
}

static instrument_type* get_instrument(int id) {
	if (id >= 0 && id < num_instruments) {
		return &instruments[id];
	} else {
		return &instruments[0];
	}
}

static void midi_note_on(midi_event_type* event) {
	byte note = event->channel.param1;
	byte velocity = event->channel.param2;
	byte channel = event->channel.channel;

	if (mt32_ok) {
		mt32_note_held[channel][note & 0x7F] = (velocity != 0);
		mt32synth_send_message((velocity == 0 ? 0x80 : 0x90) | channel, note, velocity);
		return;
	}

	int instrument_id = channel_instrument[channel];
	instrument_type* instrument = get_instrument(instrument_id);

	if (velocity == 0) {
		midi_note_off(event);
	} else if (opl_enabled_channels & (1 << channel)) {
		// Find a free OPL voice.
		int voice = -1;
		int test_voice = last_used_voice;
		for (int i = 0; i < NUM_OPL_VOICES; ++i) {
			// Don't use the same voice immediately again: that note is probably still be in the release phase.
			++test_voice;
			test_voice %= NUM_OPL_VOICES;
			if (voice_note[test_voice] == 0) {
				voice = test_voice;
				break;
			}
		}
		last_used_voice = voice;
		if (voice >= 0) {
//			printf("voice %d\n", voice);

			// Set the correct instrument for this voice.
			if (voice_instrument[voice] != instrument_id) {
				opl_write_instrument(instrument, voice);
				voice_instrument[voice] = instrument_id;
			}
			voice_note[voice] = note;
			voice_channel[voice] = channel;

			// Calculate frequency for a MIDI note: note number 69 = A4 = 440 Hz.
			// However, Prince of Persia treats notes as one octave (12 semitones) lower than that, by default.
			// A special MIDI SysEx event is used to change the frequency of all notes.
			float octaves_from_A4 = ((int)event->channel.param1 - 69 - 12 + midi_semitones_higher) / 12.0f;
			float frequency = powf(2.0f,  octaves_from_A4) * 440.0f;
			float f_number_float = frequency * (float)(1 << 20) / 49716.0f;
			int block = (int)(log2f(f_number_float) - 9) & 7;
			int f = ((int)f_number_float >> block) & 1023;
			word reg_offset = reg_single_offsets[voice];
//			opl_write_reg_masked(0xB0 + reg_offset, 0, 0x20); // Turn note off first (should not be necessary)
			opl_write_reg(0xA0 + reg_offset, f & 0xFF);
			opl_write_reg(0xB0 + reg_offset, 0x20 | (block << 2) | (f >> 8));

			// The modulator always uses its own base volume level.
			opl_write_reg_masked(0x40 + opl_reg_pair_offset(voice, 0), instrument->operators[0].ksl_tl, 0x3F);

			// The carrier volume level is calculated as a combination of its base volume and the MIDI note velocity.
			//PRINCE.EXE disassembly: seg009:6C3C
			int instr_volume = instrument->operators[1].ksl_tl & 0x3F;
			int carrier_volume = ((instr_volume + 64) * 225) / (velocity + 161);
			if (carrier_volume < 64) carrier_volume = 64;
			if (carrier_volume > 127) carrier_volume = 127;
			carrier_volume -= 64;
			opl_write_reg_masked(0x40 + opl_reg_pair_offset(voice, 1), carrier_volume, 0x3F);
		} else {
			printf("skipping note, not enough OPL voices\n");
		}

	}

}

// Starting a song partway: the events before the start are processed without sound. Their notes are only remembered,
// and the ones still held at the start are played there.
static int64_t midi_skip_us;
static byte midi_skip_velocity[MAX_MIDI_CHANNELS][128];

static void midi_play_skipped_notes(void) {
	for (int channel = 0; channel < MAX_MIDI_CHANNELS; ++channel) {
		for (int note = 0; note < 128; ++note) {
			if (midi_skip_velocity[channel][note] == 0) continue;
			midi_event_type event = {0};
			event.event_type = 0x90;
			event.channel.channel = channel;
			event.channel.param1 = note;
			event.channel.param2 = midi_skip_velocity[channel][note];
			midi_note_on(&event);
		}
	}
}

static void midi_skip_pause(void) {
	int64_t pause_us = (int64_t)ticks_to_next_pause * us_per_beat / ticks_per_beat;
	int64_t ticks = ticks_to_next_pause;
	if (pause_us < midi_skip_us) {
		midi_skip_us -= pause_us;
	} else {
		ticks = MIN(ticks, midi_skip_us * ticks_per_beat / us_per_beat);
		midi_skip_us = 0;
		midi_play_skipped_notes();
	}
	midi_current_pos += ticks;
	ticks_to_next_pause -= (int)ticks;
}

static void process_midi_event(midi_event_type* event) {
	if (midi_skip_us > 0 && (event->event_type == 0x80 || event->event_type == 0x90)) {
		midi_skip_velocity[event->channel.channel][event->channel.param1 & 0x7F] =
			event->event_type == 0x90 ? event->channel.param2 : 0;
		return;
	}
	switch (event->event_type) {
		case 0x80: // note off
			midi_note_off(event);
			break;
		case 0x90: // note on
			midi_note_on(event);
			break;
		case 0xC0: // program change
			// As in DOS, a program the bank doesn't have leaves the channel's instrument as it was.
			if (event->channel.param1 < num_instruments) {
				channel_instrument[event->channel.channel] = event->channel.param1;
			}

			if (mt32_ok) {
				mt32synth_send_message(0xC0 | event->channel.channel, event->channel.param1, 0);
			}

			break;
		case 0xA0: // aftertouch
		case 0xB0: // controller
		case 0xE0: // pitch bend
			// The OPL path ignores these.
			if (mt32_ok) {
				mt32synth_send_message(event->event_type | event->channel.channel, event->channel.param1, event->channel.param2);
			}
			break;
		case 0xD0: // channel aftertouch
			if (mt32_ok) {
				mt32synth_send_message(0xD0 | event->channel.channel, event->channel.param1, 0);
			}
			break;
		case 0xF0: // SysEx event:
			// PoP's own SysEx for the OPL path (the MT-32 ignores it): the songs' shift; MT32SND's effects mute their MT-32 channel.
			if (event->sysex.length == 7) {
				byte* data = event->sysex.data;
				if (data[2] == 0x34 && (data[3] == 0 || data[3] == 1)) {
					if (data[4] == 0) {
						midi_semitones_higher = (sbyte)(data[5] << 1) >> 1; // Make all notes higher by this amount.
					} else if (data[4] == 1 && data[5] < 16) {
						opl_enabled_channels &= ~(1 << data[5]);
					} else if (data[4] == 2 && data[5] < 16) {
						opl_enabled_channels |= 1 << data[5];
					}
				}
			}
			break;
		case 0xFF: // Meta event
			switch(event->meta.type) {
				default:
					break;
				case 0x51: { // set tempo
					if (event->meta.length < 3) break;
					byte* data = event->meta.data;
					int new_tempo = (data[0] << 16) | (data[1] << 8) | (data[2]);
					new_tempo *= (1.0f + current_midi_tempo_modifier); // tempo adjustment for specific songs
					us_per_beat = new_tempo;
				}
				break;
				case 0x54: // SMTPE offset
					break;
				case 0x58: // time signature
					break;
				case 0x2F: // end of track
					break;
			}
			break;
		default:
			break;

	}

}

#define ONE_SECOND_IN_US 1000000LL

// The victory fanfares select no programs, so in DOS they play on whatever the last song left; some programs are an octave up or down.
// They get the set they have in normal play: song 27's (the cutscene before the guards) and song 29's (meet Jaffar).
static const byte mt32_victory_programs[7] = {12, 15, 6, 8, 6, 6, 6};
static const byte mt32_victory_jaffar_programs[7] = {2, 4, 2, 2, 1, 11, 7};

static void mt32_send_fanfare_programs(void) {
	const byte* programs;
	if (current_sound == sound_37_victory) {
		programs = mt32_victory_programs;
	} else if (current_sound == sound_43_victory_Jaffar) {
		programs = mt32_victory_jaffar_programs;
	} else {
		return;
	}
	for (int channel = 0; channel < 7; ++channel) {
		mt32synth_send_message(0xC0 | channel, programs[channel], 0);
	}
}

// What the DOS game sends when a song stops: note offs, then All Notes Off and a centered bend per channel.
static void mt32_release_notes(void) {
	for (int channel = 0; channel < MAX_MIDI_CHANNELS; ++channel) {
		for (int note = 0; note < 128; ++note) {
			if (mt32_note_held[channel][note]) {
				mt32_note_held[channel][note] = false;
				mt32synth_send_message(0x80 | channel, note, 0);
			}
		}
		mt32synth_send_message(0xB0 | channel, 123, 0);
		mt32synth_send_message(0xE0 | channel, 0, 64);
	}
}

// Ends the ringing out. The lock is always taken, so the audio thread is out of the emulator afterwards.
static void mt32_stop_tail(void) {
	if (digi_audio_stream == NULL) {
		return;
	}
	SDL_LockAudioStream(digi_audio_stream);
	mt32_tail_frames = 0;
	SDL_UnlockAudioStream(digi_audio_stream);
}

// Starts the ringing out of a song that has ended or been stopped.
static void mt32_start_tail(void) {
	mt32_tail_fading = false;
	mt32_tail_fade_left = 0;
	mt32_tail_window_frames = 0;
	mt32_tail_window_peak = 0;
	mt32_tail_frames = MT32_TAIL_SECONDS * mixing_freq;
}

// Lets the last notes of an ended song ring out, fades the quiet rest, then runs the emulator out unheard.
void mt32_tail_callback(Uint8* stream, int len) {
	static short tail_buffer[4096];
	int frames_needed = len / 4;
	int fade_frames = MT32_TAIL_FADE_MS * mixing_freq / 1000;
	int window_frames = MT32_TAIL_WINDOW_MS * mixing_freq / 1000;
	while (frames_needed > 0 && mt32_tail_frames > 0) {
		int advance_frames = MIN(frames_needed, mt32_tail_frames);
		advance_frames = MIN(advance_frames, (int)(sizeof(tail_buffer) / sizeof(tail_buffer[0]) / 2));
		if (!mt32_tail_fading) {
			advance_frames = MIN(advance_frames, window_frames - mt32_tail_window_frames);
		}
		mt32synth_generate_stream(tail_buffer, advance_frames);
		if (!mt32_tail_fading) {
			for (int sample = 0; sample < advance_frames * 2; ++sample) {
				mt32_tail_window_peak = MAX(mt32_tail_window_peak, abs(tail_buffer[sample]));
			}
			mt32_tail_window_frames += advance_frames;
		}
		bool unheard = mt32_tail_fading && mt32_tail_fade_left == 0;
		if (is_sound_on && enable_music && !unheard) {
			for (int sample = 0; sample < advance_frames * 2; ++sample) {
				int tail_sample = tail_buffer[sample];
				if (mt32_tail_fading) {
					int fade_left = mt32_tail_fade_left - sample / 2;
					tail_sample = (fade_left > 0) ? tail_sample * fade_left / fade_frames : 0;
				}
				int mixed = (int)((short*)stream)[sample] + tail_sample;
				if (mixed > 32767) {
					mixed = 32767;
				} else if (mixed < -32768) {
					mixed = -32768;
				}
				((short*)stream)[sample] = (short)mixed;
			}
		}
		frames_needed -= advance_frames;
		stream += advance_frames * 4;
		if (mt32synth_is_active()) {
			mt32_tail_frames -= advance_frames;
		} else {
			mt32_tail_frames = 0;
		}
		if (mt32_tail_fading && mt32_tail_fade_left > 0) {
			mt32_tail_fade_left = MAX(mt32_tail_fade_left - advance_frames, 0);
			if (mt32_tail_fade_left == 0) {
				mt32synth_flush_reverb(); // nothing is heard any more: the reverb need not be run out
			}
		}
		if (!mt32_tail_fading && mt32_tail_window_frames >= window_frames) {
			if (mt32_tail_window_peak < MT32_TAIL_QUIET_LEVEL) {
				mt32_tail_fading = true;
				mt32_tail_fade_left = fade_frames;
			}
			mt32_tail_window_frames = 0;
			mt32_tail_window_peak = 0;
		}
		if (mt32_tail_frames == 0) {
			mt32synth_flush_reverb(); // nothing of this song is left to come back under the next one
		}
	}
	// Once unheard, the emulator is run ahead for a few milliseconds per call, to be finished sooner.
	if (mt32_tail_frames > 0 && mt32_tail_fading && mt32_tail_fade_left == 0) {
		Uint64 budget = SDL_GetPerformanceFrequency() * MT32_RUN_AHEAD_MS / 1000;
		Uint64 start = SDL_GetPerformanceCounter();
		while (mt32_tail_frames > 0 && SDL_GetPerformanceCounter() - start < budget) {
			mt32synth_generate_stream(tail_buffer, MT32_RUN_AHEAD_FRAMES);
			mt32_tail_frames = mt32synth_is_active() ? MAX(mt32_tail_frames - MT32_RUN_AHEAD_FRAMES, 0) : 0;
		}
		if (mt32_tail_frames == 0) {
			mt32synth_flush_reverb();
		}
	}
}

void midi_callback(void* userdata, Uint8* stream, int len) {
	if (!midi_playing || len <= 0) return;
	int frames_needed = len / 4;
	static short temp_buffer[4096];
	while (frames_needed > 0) {
		if (ticks_to_next_pause > 0 && midi_skip_us > 0) {
			midi_skip_pause();
		} else if (ticks_to_next_pause > 0) {
			// Fill the audio buffer (we have already processed the MIDI events up till this point)
			int64_t us_to_next_pause = (int64_t)ticks_to_next_pause * us_per_beat / ticks_per_beat;
			int64_t us_needed = frames_needed * ONE_SECOND_IN_US / mixing_freq;
			int64_t advance_us = MIN(us_to_next_pause, us_needed);
			int available_frames = (int)(((advance_us * mixing_freq) + ONE_SECOND_IN_US - 1) / ONE_SECOND_IN_US); // round up.
			int advance_frames = MIN(available_frames, frames_needed);
			advance_frames = MIN(advance_frames, (int)(sizeof(temp_buffer) / sizeof(temp_buffer[0]) / 2));
			advance_us = advance_frames * ONE_SECOND_IN_US / mixing_freq; // recalculate, in case the rounding up increased this.
			if (mt32_ok) {
				mt32synth_generate_stream(temp_buffer, advance_frames);
			} else {
				OPL3_GenerateStream(&opl_chip, temp_buffer, advance_frames);
			}
			if (is_sound_on && enable_music) {
				for (int sample = 0; sample < advance_frames * 2; ++sample) {
					// A plain += would overflow.
					int mixed = (int)((short*)stream)[sample] + (int)temp_buffer[sample];
					if (mixed > 32767) {
						mixed = 32767;
					} else if (mixed < -32768) {
						mixed = -32768;
					}
					((short*)stream)[sample] = (short)mixed;
				}
			}

			frames_needed -= advance_frames;
			stream += advance_frames * 4;
			// Advance the current MIDI tick position.
			// Keep track of the partial ticks that have elapsed so that we do not fall behind.
			float ticks_elapsed_float = (float)advance_us * ticks_per_beat / us_per_beat;
			int64_t ticks_elapsed = (int64_t) ticks_elapsed_float;
			midi_current_pos_fract_part += (ticks_elapsed_float - ticks_elapsed);
			if (midi_current_pos_fract_part > 1.0f) {
				midi_current_pos_fract_part -= 1.0f;
				ticks_elapsed += 1;
			}
			midi_current_pos += ticks_elapsed;
			ticks_to_next_pause -= ticks_elapsed;
		} else {
			// Need to process MIDI events on one or more tracks.
			int num_finished_tracks = 0;
			for (int track_index = 0; track_index < num_midi_tracks; ++track_index) {
				midi_track_type* track = &midi_tracks[track_index];

				while (midi_current_pos >= track->next_pause_tick) {
					int events_left = track->num_events - track->event_index;
					if (events_left > 0) {
						midi_event_type* event = &track->events[track->event_index];
						track->event_index++;
//						print_midi_event(track_index, track->event_index-1, event);
						process_midi_event(event);

						// Need to look ahead: must delay processing of the next event, if there is a pause.
						if (events_left > 1) {
							midi_event_type* next_event = &track->events[track->event_index];
							if (next_event->delta_time != 0) {
								track->next_pause_tick += next_event->delta_time;
							}
						}
					} else {
						// reached the last event in this track.
						++num_finished_tracks;
						break;
					}
				}
			}
			if (num_finished_tracks >= num_midi_tracks) {
				if (mt32_ok) {
					// The song is over for the game, but the MT-32 is left to ring out.
					midi_playing = 0;
					free_parsed_midi(&parsed_midi);
					mt32_start_tail();
					mt32_tail_callback(stream, frames_needed * 4);
					return;
				}
				// All tracks have finished. Fill the remaining samples with silence and stop playback.
				SDL_memset(stream, 0, frames_needed * 4);
//				printf("midi_callback(): sound ended\n");
				midi_playing = 0;
				free_parsed_midi(&parsed_midi);
				return;
			} else {
				// Need to delay (let the OPL chip do its work) until one of the tracks needs to process a MIDI event again.
				int64_t first_next_pause_tick = INT64_MAX;
				for (int i = 0; i < num_midi_tracks; ++i) {
					midi_track_type* track = &midi_tracks[i];
					if (track->event_index >= track->num_events || midi_current_pos >= track->next_pause_tick) continue;
					first_next_pause_tick = MIN(first_next_pause_tick, track->next_pause_tick);
				}
				if (first_next_pause_tick == INT64_MAX) {
					printf("MIDI: Couldn't figure out how long to delay (this is a bug)\n");
					quit(1);
				}
				ticks_to_next_pause = (int)(first_next_pause_tick - midi_current_pos);
				if (ticks_to_next_pause < 0) {
					printf("Tried to delay a negative amount of time (this is a bug)\n"); // This should never happen?
					quit(1);
				}
//				printf("                             delaying %d ticks = %.3f s\n",
//				       ticks_to_next_pause, (((us_per_beat / ticks_per_beat) * (dword)ticks_to_next_pause) / 1e6f));
			}
		}
	}
}


void stop_midi() {
	if (digi_audio_stream == NULL) return;
//	SDL_PauseAudio(1);
	// Checked under the lock: the audio callback frees the song when it ends.
	SDL_LockAudioStream(digi_audio_stream);
	if (!midi_playing) {
		SDL_UnlockAudioStream(digi_audio_stream);
		return;
	}
	midi_playing = 0;
	if (mt32_ok) {
		// As the DOS game does, but with the reverb emptied too, so a stopped song is gone sooner.
		mt32_release_notes();
		mt32synth_flush_reverb();
		mt32_start_tail();
	}
	free_parsed_midi(&parsed_midi);
	SDL_UnlockAudioStream(digi_audio_stream);
}

static void* mt32_init_data;
static parsed_midi_type mt32_init_parsed;
static bool mt32_init_parsed_ok;

void free_midi_resources(void) {
	// The audio thread must be out of the emulator before it is freed.
	stop_midi();
	mt32_stop_tail();
	free(instruments_data);
	// MT-32 cleanup - no need for a guard - no-ops
	instruments_data = NULL;
	if (mt32_init_parsed_ok) {
		free_parsed_midi(&mt32_init_parsed);
		mt32_init_parsed_ok = false;
	}
	free(mt32_init_data);
	mt32_init_data = NULL;
	mt32synth_free();
	mt32_ok = 0;
}

// parse_midi() trusts the chunk lengths, so check that the header and every track lie inside the
// resource (a tag byte, then the MIDI data) and that each track ends with End of Track.
bool midi_chunks_fit(const byte* data, int size) {
	int pos = 1;
	if (size < pos + 14 || memcmp(data + pos, "MThd", 4) != 0) return false;
	int num_tracks = (data[pos + 10] << 8) | data[pos + 11];
	pos += 14;
	for (int track = 0; track < num_tracks; ++track) {
		if (size - pos < 8 || memcmp(data + pos, "MTrk", 4) != 0) return false;
		dword length = ((dword)data[pos + 4] << 24) | (data[pos + 5] << 16) | (data[pos + 6] << 8) | data[pos + 7];
		pos += 8;
		if (length < 3 || length > (dword)(size - pos)) return false;
		pos += (int)length;
		if (memcmp(data + pos - 3, "\xFF\x2F\x00", 3) != 0) return false;
	}
	return true;
}

// Reads PoP's MT-32 init (id -1) from PRINCE.DAT: load_from_opendats_alloc never matches a 16-bit 0xFFFF id.
static void* load_mt32_init_from_dat(dat_type* dat, int* out_size) {
	if (dat == NULL || dat->handle == NULL || dat->dat_table == NULL) {
		return NULL;
	}
	dat_table_type* table = dat->dat_table;
	int count = SDL_Swap16LE(table->res_count);
	for (int i = 0; i < count; ++i) {
		// 0xFFFF == resource id -1
		if (SDL_Swap16LE(table->entries[i].id) != 0xFFFF) {
			continue;
		}
		int size = (int) SDL_Swap16LE(table->entries[i].size);
		if (size <= 4) {
			return NULL;
		}
		if (fseek(dat->handle, SDL_Swap32LE(table->entries[i].offset), SEEK_SET) != 0) {
			return NULL;
		}
		byte checksum;
		if (fread(&checksum, 1, 1, dat->handle) != 1) {
			return NULL;
		}
		void* buf = malloc((size_t) size);
		if (buf == NULL) {
			return NULL;
		}
		if (fread(buf, 1, (size_t) size, dat->handle) != (size_t) size) {
			free(buf);
			return NULL;
		}
		*out_size = size;
		return buf;
	}
	// no resource -1 in this DAT (e.g. a pre-1.3 PRINCE.DAT)
	return NULL;
}

// Reads PoP's MT-32 init from a loose res65535.bin file.
static void* load_mt32_init_file(const char* path, int* out_size) {
	FILE* initf = fopen(path, "rb");
	if (initf == NULL) {
		return NULL;
	}
	void* buf = NULL;
	struct stat st;
	if (fstat(fileno(initf), &st) == 0 && st.st_size > 4 && st.st_size <= INT_MAX) {
		buf = malloc((size_t) st.st_size);
		if (buf != NULL && fread(buf, 1, (size_t) st.st_size, initf) != (size_t) st.st_size) {
			free(buf);
			buf = NULL;
		}
	}
	fclose(initf);
	if (buf != NULL) {
		*out_size = (int) st.st_size;
	}
	return buf;
}

void init_midi() {
	static bool initialized = false;
	if (initialized) return;
	initialized = true;

	instruments = &hardcoded_instrument; // unused if instruments can be loaded normally.
	int size;
	dat_type* dathandle = open_dat("PRINCE.DAT", 0);
	// The adlib option takes PoP 1.3's bank (with the effects' instruments) from data/MT32SND1, before PRINCE.DAT's.
	dat_type* adlib_dathandle = sound_mode == smAdlib ? open_dat("MT32SND1.DAT", 0) : NULL;
	instruments_data = load_from_opendats_alloc(1, "bin", NULL, &size);
	if (adlib_dathandle != NULL) close_dat(adlib_dathandle);
	if (!instruments_data) {
		printf("Missing MIDI instruments data (resource 1)\n");
	} else {
		num_instruments = *(byte*)instruments_data;
		if (size == 1 + num_instruments * (int)sizeof(instrument_type)) {
			instruments = (instrument_type*) ((byte*)instruments_data + 1);
		} else {
			printf("MIDI instruments data (resource 1) is not the expected size\n");
			num_instruments = 1;
		}
	}

	// PoP's MT-32 custom-timbre init (a sound tag byte, then the MThd data), looked up like any resource:
	// PRINCE.DAT (open_dat() takes a mod's first), then the mod's data folder, then the game's.
	mt32_init_data = load_mt32_init_from_dat(dathandle, &size);
	if (mt32_init_data == NULL && use_custom_levelset && !skip_mod_data_files) {
		char mod_init_path[POP_MAX_PATH];
		snprintf_check(mod_init_path, sizeof(mod_init_path), "%s/data/PRINCE/res65535.bin", mod_data_path);
		mt32_init_data = load_mt32_init_file(locate_file(mod_init_path), &size);
	}
	if (mt32_init_data == NULL) {
		mt32_init_data = load_mt32_init_file(locate_file("data/PRINCE/res65535.bin"), &size);
	}

	if (mt32_init_data != NULL && !midi_chunks_fit(mt32_init_data, size)) {
		printf("MT-32: init sequence is truncated or malformed\n");
		free(mt32_init_data);
		mt32_init_data = NULL;
	}

	if (mt32_init_data != NULL) {
		sound_buffer_type* initbuf = (sound_buffer_type*) mt32_init_data;
		mt32_init_parsed_ok = parse_midi((midi_raw_chunk_type*) &initbuf->midi, &mt32_init_parsed);
		if (!mt32_init_parsed_ok) {
			printf("MT-32: could not parse init sequence (res65535.bin)\n");
		}
	}

	if (dathandle != NULL) close_dat(dathandle);
}

int midi_instrument_count(void) {
	init_midi();
	return num_instruments;
}

// Sends one complete SysEx packet of PoP's init to the MT-32.
static void mt32_flush_sysex(byte* buf, int len, int* sent) {
	if (len > 1 && buf[len - 1] == 0xF7) {
		mt32synth_send_sysex_now(buf, len);
		++(*sent);
	}
}

// Uploads PoP's custom timbres: every SysEx of the init sequence, in order. Sent once, before the first song.
static void mt32_send_init(void) {
	if (!mt32_init_parsed_ok) return;

	enum { MT32_SYSEX_MAX = 4096 };
	static byte packet[MT32_SYSEX_MAX];
	int plen = 0;
	bool in_sysex = false;
	int sent = 0;

	for (int t = 0; t < mt32_init_parsed.num_tracks; ++t) {
		midi_track_type* track = &mt32_init_parsed.tracks[t];
		for (int i = 0; i < track->num_events; ++i) {
			midi_event_type* event = &track->events[i];
			int et = event->event_type;
			if (et != 0xF0 && et != 0xF7) {
				continue; // not part of a SysEx
			}

			int slen = (int) event->sysex.length;
			const byte* data = event->sysex.data;

			if (et == 0xF0) {
				// Start of a new SysEx. (If a previous one was somehow left open, drop it.)
				plen = 0;
				in_sysex = true;
				if (plen < MT32_SYSEX_MAX) packet[plen++] = 0xF0;
			} else if (!in_sysex) {
				continue; // stray continuation with no start; ignore
			}

			// Append this fragment's bytes.
			for (int b = 0; b < slen && plen < MT32_SYSEX_MAX; ++b) {
				packet[plen++] = data[b];
			}

			// If this fragment completed the message (ends in 0xF7), flush it.
			if (plen > 0 && packet[plen - 1] == 0xF7) {
				mt32_flush_sysex(packet, plen, &sent);
				plen = 0;
				in_sysex = false;
			}
		}
	}
	(void) sent;
}

// Brings the MT-32 emulator up, once: the library, a ROM pair and PoP's init must all be there, or OPL is used.
void init_mt32(void) {
	static int mt32_init_tried = 0;
	if (!mt32_init_tried) {
		mt32_init_tried = 1;
		// OPL is forced by a negative mt32_dac, an unusable mt32_rom_path, or "sblaster" or "adlib" (as in PoP 1.3+).
		if (mt32_dac < 0 || mt32_rom_path[0] == '\0' || check_param("sblaster") || sound_mode == smAdlib) {
			mt32_ok = 0;
			return;
		}
		init_digi();
		init_midi();
		// The default path is relative to the executable, wherever the game was started from.
		const char* rom_dir = locate_file(mt32_rom_path);
		if (!digi_unavailable && mt32synth_init(digi_audiospec->freq, rom_dir)) {
			if (mt32_init_parsed_ok) {
				mt32_send_init();
				mt32_ok = 1;
			} else {
				mt32synth_free();
				mt32_ok = 0;
			}
		} else {
			mt32_ok = 0;
		}
		if (mt32_ok) {
			printf("MT-32: Using Roland emulation for MIDI music.\nDAC: %s, Quality: %d, Reverb: %s.\n",
			       get_dac_name(mt32_dac), mt32_quality, mt32_reverb ? "on" : "off");
		}
	}
}

void play_midi_sound(sound_buffer_type* buffer, double sound_pos) {
	stop_midi();
	if (buffer == NULL) return;
	init_digi();
	if (digi_unavailable) return;
	init_midi();

	if (!parse_midi((midi_raw_chunk_type*) &buffer->midi, &parsed_midi)) {
		printf("Error reading MIDI music\n");
		return;
	}

	// The MT-32 keeps the last song's instruments, as in the DOS game; the victory songs get theirs in mt32_send_fanfare_programs().
	if (!mt32_ok) {
		// Initialize the OPL chip.
		opl_reset(digi_audiospec->freq);
		opl_write_reg(0x105, 0x01); // OPL3 enable (note: the PoP1 Adlib sounds don't actually use OPL3 extensions)
		for (int voice = 0; voice < NUM_OPL_VOICES; ++voice) {
			opl_write_instrument(&instruments[0], voice);
			voice_instrument[voice] = 0;
			voice_note[voice] = 0;
		}
		for (int channel = 0; channel < MAX_MIDI_CHANNELS; channel++) {
			channel_instrument[channel] = channel < num_instruments ? channel : 0;
		}
	}

	midi_current_pos = 0;
	midi_current_pos_fract_part = 0;
	ticks_to_next_pause = 0;
	midi_tracks = parsed_midi.tracks;
	num_midi_tracks = parsed_midi.num_tracks;
	midi_semitones_higher = 0;
	opl_enabled_channels = 0xFFFF;
	us_per_beat = 500000; // default tempo (500000 us/beat == 120 bpm)
	current_midi_tempo_modifier = midi_tempo_modifiers[current_sound];
	ticks_per_beat = parsed_midi.ticks_per_beat;
	mixing_freq = digi_audiospec->freq;
	midi_skip_us = (int64_t)(sound_pos * ONE_SECOND_IN_US);
	memset(midi_skip_velocity, 0, sizeof(midi_skip_velocity));
	SDL_LockAudioStream(digi_audio_stream);
	midi_playing = 1;
	if (mt32_ok) {
		// One unheard frame sends the opening events now, as the DOS driver does, even if the song is stopped at once.
		short first_frame[2] = {0, 0};
		mt32_release_notes(); // DOS sends this before every song too, also after one that ended by itself
		mt32synth_flush_reverb();
		mt32_send_fanfare_programs();
		midi_callback(NULL, (Uint8*)first_frame, sizeof(first_frame));
	}
	SDL_UnlockAudioStream(digi_audio_stream);
	SDL_ResumeAudioStreamDevice(digi_audio_stream);
}
