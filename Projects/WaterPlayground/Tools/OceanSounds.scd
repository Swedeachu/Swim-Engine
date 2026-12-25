// The sounds of the sea. Everything is synthesized here: no samples.
//
//   sclang OceanSounds.scd <scratch folder> <output folder>
//
// All sounds are rendered into one file without a real-time server, then cut apart,
// levelled and written as 48 kHz 16-bit WAV files into a folder Ocean
// (Assets/Audio/Ocean of the project).
// A sound's seed depends on how many are before it: the files there were made when this script
// had more in it, so what it makes now has other noise in the same sounds.
(
var args = thisProcess.argv;
var scratch = args[0] ? Platform.defaultTempDir;
var outDir = args[1] ? (scratch +/+ "out");
var rate = 48000;
var defs = List.new;
var sounds = List.new;
var score = List.new;
var cursor = 0.25;
var seed = 1000;
var folder = "Ocean";
var def, sound, play, hit, soft;

thisThread.randSeed = 20261130;

def = { |name, func| defs.add(SynthDef(name, func)) };

// kind: \shot (as it is), \xfade (a loop whose end fades into its start; `extra` seconds are
// rendered for it) or \wrap (a loop whose tail, `extra` long, is added to its start).
sound = { |name, length, level, func, kind = \shot, channels = 1, extra = 0|
	sounds.add((name: folder +/+ name, start: cursor, length: length, level: level, kind: kind, channels: channels, extra: extra));
	func.value(cursor);
	cursor = cursor + length + extra + 4; // Room for tails, so no sound reaches the next one.
};

play = { |time, name, params|
	seed = seed + 1;
	score.add([time, [\s_new, name, -1, 0, 0] ++ (params ++ [\seed, seed]).asOSCArgArray]);
};

hit = { |time, params| play.(time, \hit, params) };
soft = { |time, note, amp, ring = 1.2, pan = 0, rise = 0.04|
	play.(time, \soft, [\freq, note.midicps, \amp, amp, \ring, ring, \pan, pan, \rise, rise]);
};

// --- Instruments ---------------------------------------------------------------------

// A blast. `size` stretches it, `bright` is how close it sounds.
def.(\blast, {
	var size = \size.ir(1), crack, body, sub, rumble, debris, sig;
	RandSeed.ir(1, \seed.ir(1));
	crack = HPF.ar(WhiteNoise.ar, 900) * EnvGen.ar(Env.perc(0.0005, 0.05, 1, -5)) * \bright.ir(1) * 1.6;
	body = LPF.ar(WhiteNoise.ar + (BrownNoise.ar * 2), EnvGen.kr(Env([7500 * \bright.ir(1), 900, 110], [0.12 * size, 1.1 * size], \exp)));
	body = (body * EnvGen.ar(Env([0, 1, 0.4, 0], [0.002, 0.25 * size, 1.4 * size], [0, -3, -3])) * 3.2).tanh;
	sub = SinOsc.ar(EnvGen.ar(Env([115, 44, 24], [0.12 * size, 1.1 * size], \exp)));
	sub = (sub * EnvGen.ar(Env([0, 1, 0], [0.003, 1.5 * size], [0, -3])) * 2.6).tanh;
	rumble = LPF.ar(BrownNoise.ar, 170) * LFNoise2.kr(9).range(0.35, 1) *
		EnvGen.ar(Env([0, 1, 0], [0.25, 3.0 * size], [2, -3])) * 5;
	debris = Decay2.ar(Dust.ar(XLine.kr(90, 4, 1.8 * size)), 0.001, 0.02) * PinkNoise.ar;
	debris = BPF.ar(debris, LFNoise1.kr(14).exprange(500, 2600), 0.7) * EnvGen.kr(Env([0, 1, 0], [0.3, 1.7 * size])) * \debris.ir(1) * 3;
	sig = (crack + body + (sub * 0.9) + rumble + debris) * 0.7;
	sig = FreeVerb.ar(sig.tanh, 0.22, 0.9, 0.6) * EnvGen.kr(Env.linen(0, 3.2 * size, 0.8), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) ! 2);
});

// Water thrown up and raining back down.
def.(\splash, {
	var size = \size.ir(1), slap, sheet, rain, plunge, sig;
	RandSeed.ir(1, \seed.ir(1));
	slap = LPF.ar(PinkNoise.ar, 1900 / size) * EnvGen.ar(Env.perc(0.002, 0.14 * size, 1, -4)) * 3;
	plunge = SinOsc.ar(XLine.ar(150 / size, 55 / size, 0.2 * size)) * EnvGen.ar(Env.perc(0.004, 0.3 * size, 1, -4)) * 0.7;
	sheet = BPF.ar(WhiteNoise.ar, EnvGen.kr(Env([700, 3000, 1300], [0.2 * size, 1.1 * size], \exp)), 0.9);
	sheet = sheet * LFNoise2.kr(24).range(0.5, 1) * EnvGen.ar(Env([0, 1, 0.35, 0], [0.05 * size, 0.3 * size, 0.9 * size], [1, -3, -2]));
	rain = Mix.fill(3, { |i|
		BPF.ar(Decay2.ar(Dust.ar(130), 0.001, 0.012) * WhiteNoise.ar, [1500, 2700, 4300][i] * LFNoise1.kr(7).range(0.8, 1.2), 0.5)
	});
	rain = rain * EnvGen.ar(Env([0, 0, 1, 0], [0.12 * size, 0.35 * size, 1.1 * size], [0, 2, -2])) * 2.4;
	sig = FreeVerb.ar((slap + plunge + sheet + rain).tanh, 0.12, 0.6, 0.6);
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0, 1.5 * size, 0.4), doneAction: 2) ! 2);
});

// The sea: long swells under waves that rise, break into foam and draw back, each at its own
// pace and place.
def.(\sea, {
	var storm = \storm.ir(0), swell, waves, sig;
	RandSeed.ir(1, \seed.ir(1));
	swell = { HPF.ar(LPF.ar(BrownNoise.ar, 190 + (storm * 160)), 35) * LFNoise2.kr(0.25 + (storm * 0.2)).range(0.45, 1) * 1.4 } ! 2;
	waves = Mix.fill(5, { |i|
		var period = Rand(5.5, 9.5) / (1 + (storm * 0.5));
		var trig = Impulse.kr(period.reciprocal, Rand(0, 1));
		var rise = EnvGen.kr(Env([0, 1, 0.35, 0], [0.38, 0.17, 0.45] * period, [3, -2, -2]), trig);
		var roar = LPF.ar(PinkNoise.ar, 260 + (rise * (900 + (storm * 900)))) * rise * 1.5;
		var foam = HPF.ar(LPF.ar(PinkNoise.ar, 6200), 1300) * rise.squared * LFNoise2.kr(17).range(0.55, 1) * (0.7 + (storm * 0.6));
		Pan2.ar(roar + foam, i.linlin(0, 4, -0.85, 0.85))
	});
	sig = (swell + (waves * 0.55)).softclip;
	Out.ar(0, sig * EnvGen.kr(Env.linen(0.01, \dur.ir(34), 0.1), doneAction: 2));
});

// Air rushing past. Speed is played back as volume and pitch.
def.(\wind, {
	var sig;
	RandSeed.ir(1, \seed.ir(1));
	sig = { |i|
		var gust = LFNoise2.kr(1.1).range(0, 1);
		(BPF.ar(PinkNoise.ar, gust.linexp(0, 1, 320, 760), 0.9) * 3) +
		(BPF.ar(PinkNoise.ar, LFNoise2.kr(0.8).exprange(1200, 2300), 0.5) * gust * 2.4) +
		(HPF.ar(LPF.ar(BrownNoise.ar, 220), 70) * 0.25)
	} ! 2;
	Out.ar(0, sig * EnvGen.kr(Env.linen(0.01, \dur.ir(9), 0.1), doneAction: 2));
});

// --- The ocean -----------------------------------------------------------------------

sound.("sea_calm_loop", 32, 0.6, { |t| play.(t, \sea, [\storm, 0, \dur, 37]) }, \xfade, 2, 4);
sound.("sea_storm_loop", 32, 0.75, { |t| play.(t, \sea, [\storm, 1, \dur, 37]) }, \xfade, 2, 4);
sound.("wind_loop", 14, 0.6, { |t| play.(t, \wind, [\dur, 18]) }, \xfade, 2, 3);
4.do { |i|
	sound.("explosion_" ++ (i + 1), 5, 0.95, { |t|
		play.(t, \blast, [\size, [1, 1.2, 0.9, 1.1][i], \bright, [1, 0.8, 1.1, 0.7][i], \debris, [0.8, 1.2, 0.6, 1][i]]);
	});
};
3.do { |i|
	sound.("plume_" ++ (i + 1), 3.4, 0.8, { |t| play.(t, \splash, [\size, [2, 1.8, 2.2][i]]) });
};
4.do { |i|
	sound.("splash_" ++ (i + 1), 1.7, 0.75, { |t| play.(t, \splash, [\size, [0.8, 0.95, 0.7, 1.05][i]]) });
};

// --- Render and cut ------------------------------------------------------------------

fork {
	var master = scratch +/+ "demo_master.wav";
	var osc = scratch +/+ "demo.osc";
	var options = ServerOptions.new;
	var messages, done = Condition.new, file;

	options.numOutputBusChannels = 2;
	options.sampleRate = rate;
	options.memSize = 262144;
	options.maxNodes = 8192;
	options.verbosity = -1;
	messages = defs.collect { |d| [0.0, [\d_recv, d.asBytes]] }.asArray ++
		score.asArray.sort { |a, b| a[0] <= b[0] } ++ [[cursor + 1, [\c_set, 0, 0]]];
	File.mkdir(outDir +/+ folder);
	("Rendering" + sounds.size + "sounds," + cursor.round(0.1) + "s").postln;
	Score.new(messages).recordNRT(osc, master, nil, rate, "WAV", "float", options, "", cursor + 1, {
		done.test = true;
		done.signal;
	});
	done.wait;

	file = SoundFile.openRead(master);

	if(file.isNil) {
		"RENDER FAILED: no master file".postln;
		1.exit;
	};

	sounds.do { |s|
		var frames = (s.length * rate).asInteger;
		var extra = (s.extra * rate).asInteger;
		var channels = s.channels;
		var raw = FloatArray.newClear((frames + extra) * 2);
		var data = FloatArray.newClear(frames * channels);
		var peak = 0.0, gain, out;

		file.seek((s.start * rate).round.asInteger, 0);
		file.readData(raw);
		frames.do { |i|
			channels.do { |c|
				var value = raw[(i * 2) + c];

				if((s.kind != \shot) and: { i < extra }) {
					var tail = raw[((frames + i) * 2) + c];
					var x = i / extra;
					// Noise that does not line up keeps its loudness with an equal-power fade.
					value = if(s.kind == \wrap) { value + tail } { (value * (x * 0.5pi).sin) + (tail * (x * 0.5pi).cos) };
				};

				if(s.kind == \shot) {
					value = value * ((frames - i) / (rate * max(0.03, s.length * 0.12))).min(1);
				};

				data[(i * channels) + c] = value;
				peak = max(peak, value.abs);
			};
		};

		if((peak < 0.0001) or: { peak.isNaN }) {
			("SILENT OR BROKEN:" + s.name + peak).postln;
		} {
			gain = s.level / peak;
			data.size.do { |i| data[i] = data[i] * gain };
			out = SoundFile.new.headerFormat_("WAV").sampleFormat_("int16").numChannels_(channels).sampleRate_(rate);

			if(out.openWrite(outDir +/+ s.name ++ ".wav")) {
				out.writeData(data);
				out.close;
			} {
				("COULD NOT WRITE:" + s.name).postln;
			};
		};
	};
	file.close;
	"DEMO SOUNDS DONE".postln;
	0.exit;
};
)
