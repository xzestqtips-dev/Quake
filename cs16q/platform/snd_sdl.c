/*
 * cs16q: SDL3 sound for Quake's DMA mixer.
 * SDL pulls samples from a callback; the callback copies out of Quake's ring buffer and
 * advances the play position, which SNDDMA_GetDMAPos reports back to the mixer.
 */
#include <SDL3/SDL.h>
#include "quakedef.h"

static SDL_AudioStream *stream = NULL;
static dma_t the_shm;
static int buffersize = 0;
static volatile int bufpos = 0;
static int snd_inited = 0;

static void SDLCALL Audio_Callback (void *userdata, SDL_AudioStream *s, int additional, int total)
{
	Uint8 tmp[4096];
	(void)userdata; (void)total;

	while (additional > 0)
	{
		int chunk = additional < (int)sizeof(tmp) ? additional : (int)sizeof(tmp);
		int pos = bufpos, left = chunk, out = 0;

		while (left > 0)
		{
			int n = buffersize - pos;
			if (n > left) n = left;
			memcpy (tmp + out, shm->buffer + pos, n);
			pos += n; out += n; left -= n;
			if (pos >= buffersize) pos = 0;
		}
		bufpos = pos;
		SDL_PutAudioStreamData (s, tmp, chunk);
		additional -= chunk;
	}
}

qboolean SNDDMA_Init (void)
{
	SDL_AudioSpec spec;

	snd_inited = 0;
	if (!SDL_InitSubSystem (SDL_INIT_AUDIO))
	{
		Con_Printf ("Couldn't init SDL audio: %s\n", SDL_GetError ());
		return 0;
	}

	memset (&the_shm, 0, sizeof the_shm);
	shm = &the_shm;
	shm->speed = 44100;
	shm->samplebits = 16;
	shm->channels = 2;
	shm->samples = 16384;				/* mono samples in the ring */
	shm->submission_chunk = 1;
	shm->splitbuffer = 0;

	buffersize = shm->samples * (shm->samplebits / 8);
	shm->buffer = (unsigned char *) calloc (1, buffersize);
	if (!shm->buffer)
	{
		Con_Printf ("Couldn't allocate the sound buffer\n");
		return 0;
	}

	spec.freq = shm->speed;
	spec.format = SDL_AUDIO_S16;
	spec.channels = shm->channels;

	stream = SDL_OpenAudioDeviceStream (SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Audio_Callback, NULL);
	if (!stream)
	{
		Con_Printf ("Couldn't open the audio device: %s\n", SDL_GetError ());
		free (shm->buffer);
		shm->buffer = NULL;
		return 0;
	}

	bufpos = 0;
	shm->samplepos = 0;
	SDL_ResumeAudioStreamDevice (stream);
	snd_inited = 1;
	return 1;
}

int SNDDMA_GetDMAPos (void)
{
	if (!snd_inited) return 0;
	shm->samplepos = bufpos / (shm->samplebits / 8);
	return shm->samplepos;
}

void SNDDMA_Shutdown (void)
{
	if (!snd_inited) return;
	SDL_DestroyAudioStream (stream);		/* closes the device it opened */
	stream = NULL;
	free (shm->buffer);
	shm->buffer = NULL;
	snd_inited = 0;
}

void SNDDMA_Submit (void)
{
}
