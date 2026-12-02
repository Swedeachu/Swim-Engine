// The demos' sounds. Everything is synthesized here: no samples.
//
//   sclang DemoSounds.scd <scratch folder> <output folder>
//
// All sounds are rendered into one file without a real-time server, then cut apart,
// levelled and written as 48 kHz 16-bit WAV files, in one folder for each demo
// (Assets/Audio/PortalLab, Menu and Ocean).
//
// The caster, the rifts and what is made of light are synthesizers: moving, resonant tones
// with a little static, hardly any noise and no drums. What is solid is mostly shaped noise
// and short, wide resonances. Tones always move or swell in: bare ringing partials sound like
// plucked strings.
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
var folder = "PortalLab";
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

// A shot leaving the caster: a round, low pulse that gives way downward, a little charge
// on its edge, and soft air after it. Nothing in it is high or sharp.
def.(\cast, {
	var up = \tone.ir(1), pitch, core, edge, sub, spark, air, sig;
	RandSeed.ir(1, \seed.ir(1));
	pitch = EnvGen.ar(Env([250, 420, 190, 120] * up, [0.018, 0.14, 0.4], [1, -3, -2]));
	core = { |i|
		SinOsc.ar(pitch * [1, 1.005][i], SinOsc.ar(pitch * 0.5) * EnvGen.kr(Env([0.4, 1.7, 0.2], [0.03, 0.3], -3))) +
			(LFTri.ar(pitch * [0.501, 0.499][i]) * 0.5)
	} ! 2;
	core = core * EnvGen.ar(Env([0, 1, 0.4, 0], [0.012, 0.1, 0.34], [1, -3, -3]));
	edge = { |i| RLPF.ar(LFSaw.ar(pitch * [0.498, 0.502][i]), EnvGen.kr(Env([400, 1500, 260], [0.02, 0.28], -3)), 0.6) } ! 2;
	edge = edge * EnvGen.ar(Env([0, 0.4, 0], [0.01, 0.26], [1, -3]));
	sub = SinOsc.ar(pitch * 0.37) * EnvGen.ar(Env([0, 0.55, 0], [0.015, 0.26], [1, -3]));
	spark = { BPF.ar(Decay2.ar(Dust.ar(90), 0.002, 0.012) * PinkNoise.ar, 1300, 0.6) } ! 2;
	spark = spark * EnvGen.ar(Env([0, 0.9, 0], [0.02, 0.22], [1, -3]));
	air = { BPF.ar(PinkNoise.ar, EnvGen.kr(Env([500, 1150, 330], [0.06, 0.55], -2)), 0.8) } ! 2;
	air = air * EnvGen.ar(Env([0, 0.5, 0.2, 0], [0.04, 0.16, 0.5], [2, -2, -3]));
	sig = LPF.ar(((core + edge + sub) * 0.75).tanh + spark + air, 2600);
	sig = FreeVerb2.ar(sig[0], sig[1], 0.2, 0.7, 0.75) * EnvGen.kr(Env.linen(0, 0.9, 0.45), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig));
});

// A rift opening: a warble that climbs, slows down and settles on the rift's own note.
def.(\unfold, {
	var up = \tone.ir(1), base, wobble, tones, shine, low, sig;
	RandSeed.ir(1, \seed.ir(1));
	wobble = SinOsc.kr(EnvGen.kr(Env([26, 17, 4], [0.22, 0.8], -2))) * EnvGen.kr(Env([0.16, 0.1, 0.004], [0.2, 0.7], -3));
	base = EnvGen.ar(Env([82, 220, 196] * up, [0.2, 0.35], [2, -3])) * (1 + wobble);
	tones = { |i|
		var detune = [1, 1.006][i];
		Mix([1, 1.5, 2].collect { |ratio, k|
			SinOsc.ar(base * ratio * detune, SinOsc.ar(base * ratio * 0.5) * EnvGen.kr(Env([0.3, 2.6, 0.5], [0.16, 0.9], -2))) * [0.55, 0.3, 0.2][k]
		})
	} ! 2;
	tones = RLPF.ar(tones, EnvGen.kr(Env([400, 2100, 600], [0.18, 1.0], -2)), 0.7);
	tones = tones * EnvGen.ar(Env([0, 1, 0.5, 0], [0.07, 0.22, 0.95], [2, -3, -3]));
	shine = { Mix.fill(4, { |k| SinOsc.ar(base * [4.02, 5.01, 6.03, 8.02][k] * LFNoise2.kr(5).range(0.994, 1.006)) * LFNoise2.kr(13).range(0, 0.02) }) } ! 2;
	shine = shine * EnvGen.ar(Env([0, 1, 0], [0.18, 1.0], [2, -2]));
	low = SinOsc.ar(base * 0.25) * EnvGen.ar(Env([0, 0.45, 0], [0.16, 0.8], [2, -3]));
	sig = (tones + shine + low).tanh;
	sig = FreeVerb2.ar(sig[0], sig[1], 0.3, 0.85, 0.35) * EnvGen.kr(Env.linen(0, 1.5, 0.6), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig));
});

// The same the other way around: it lets go, speeds up and falls into nothing.
def.(\fold, {
	var base, wobble, tones, sig;
	RandSeed.ir(1, \seed.ir(1));
	wobble = SinOsc.kr(XLine.kr(5, 32, 0.4)) * Line.kr(0.01, 0.16, 0.4);
	base = EnvGen.ar(Env([294, 340, 62], [0.08, 0.4], [1, 2])) * (1 + wobble);
	tones = { |i|
		Mix([1, 1.5, 2].collect { |ratio, k|
			SinOsc.ar(base * ratio * [1, 1.006][i], SinOsc.ar(base * ratio * 0.5) * Line.kr(0.6, 2.8, 0.4)) * [0.55, 0.3, 0.2][k]
		})
	} ! 2;
	tones = RLPF.ar(tones, XLine.kr(3800, 350, 0.5), 0.5) * EnvGen.ar(Env([0, 1, 0.7, 0], [0.03, 0.25, 0.28], [1, 0, -2]));
	sig = FreeVerb2.ar(tones[0], tones[1], 0.28, 0.8, 0.45);
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0, 0.8, 0.4), doneAction: 2));
});

// A shot that finds nothing to open: its tone breaks up and the charge crackles away.
def.(\fizzle, {
	var pitch, tone, grains, sig;
	RandSeed.ir(1, \seed.ir(1));
	pitch = EnvGen.ar(Env([880, 420, 130], [0.09, 0.35], -2)) * (1 + (LFNoise0.kr(34) * Line.kr(0.04, 0.3, 0.4)));
	tone = SinOsc.ar(pitch, SinOsc.ar(pitch * 1.41) * 2.4) + (LFTri.ar(pitch * 0.5) * 0.5);
	tone = tone * (LFPulse.kr(XLine.kr(36, 11, 0.4), 0, 0.6).lag(0.004)) * EnvGen.ar(Env([0, 0.8, 0], [0.005, 0.42], [1, -3]));
	grains = Decay2.ar(Dust.ar(XLine.kr(300, 12, 0.6)), 0.0006, 0.006) * Pulse.ar(LFNoise0.kr(60).exprange(200, 900));
	grains = HPF.ar(grains, 1400) * Line.kr(1, 0, 0.65) * 1.2;
	sig = FreeVerb.ar((tone + grains).tanh, 0.22, 0.6, 0.5);
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0, 0.7, 0.25), doneAction: 2) ! 2);
});

// Going through: a glassy tone bends up, over and down past the ears, on a soft low note.
def.(\passage, {
	var dir = \dir.ir(1), up = \tone.ir(1), bend, tones, pan, low, sig, tail;
	RandSeed.ir(1, \seed.ir(1));
	bend = EnvGen.ar(Env([196, 587, 261.6] * up, [0.15, 0.45], [2, -3]));
	tones = Mix([1, 1.5, 2.01, 3.02].collect { |ratio, k|
		SinOsc.ar(bend * ratio * (1 + SinOsc.kr(5.5 + k, k, 0.005)), SinOsc.ar(bend * ratio * 0.25) * EnvGen.kr(Env([0.2, 3, 0.2], [0.15, 0.5], -2))) *
			[0.5, 0.34, 0.2, 0.1][k]
	});
	tones = LPF.ar(tones, EnvGen.kr(Env([700, 5200, 900], [0.15, 0.6], -2)));
	tones = tones * EnvGen.ar(Env([0, 1, 0.4, 0], [0.12, 0.14, 0.6], [2, -3, -3]));
	pan = EnvGen.kr(Env([dir.neg, dir], [0.5], \sin)) * 0.75;
	low = SinOsc.ar(EnvGen.ar(Env([98, 65.4], [0.5], -2)) * up) * EnvGen.ar(Env([0, 0.55, 0], [0.12, 0.7], [1, -3]));
	sig = Pan2.ar(tones, pan) + (low ! 2);
	tail = FreeVerb2.ar(HPF.ar(sig[0], 200), HPF.ar(sig[1], 200), 1, 0.88, 0.35);
	sig = (sig + (tail * 0.55)).tanh;
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0, 1.2, 0.5), doneAction: 2));
});

// One note of a sequence: a fat synthesizer bass-to-lead voice. Its filter opens and shuts
// while it is held, so it speaks instead of being plucked.
def.(\step, {
	var f = \freq.ir(220), hold = \hold.ir(0.08), bright = \bright.ir(1), sig, env;
	RandSeed.ir(1, \seed.ir(1));
	env = EnvGen.ar(Env([0, 1, 0.85, 0], [0.006, hold, 0.09], [1, 0, -3]), doneAction: 2);
	sig = { |i| Mix(LFSaw.ar(f * [0.996, 1.004] * [1, 1.0015][i], Rand(0, 2))) + (Pulse.ar(f * 0.5, 0.42) * 0.8) } ! 2;
	sig = MoogFF.ar(sig * 0.6, (EnvGen.kr(Env([500, 3600 * bright, 750], [0.02, hold + 0.05], [2, -2])) + (f * 1.2)).clip(100, 12000), 2.1);
	sig = (sig * 1.8).tanh * env * \amp.ir(0.3);
	Out.ar(0, Balance2.ar(sig[0], sig[1], \pan.ir(0)));
});

// A thing coming apart: its tone climbs and frays while ever smaller sparks come off it.
def.(\dissolve, {
	var pitch, tone, sparks, low, sig;
	RandSeed.ir(1, \seed.ir(1));
	pitch = EnvGen.ar(Env([220, 330, 1250], [0.12, 1.2], [0, 2]));
	tone = { |i|
		SinOsc.ar(pitch * [1, 1.011][i], SinOsc.ar(pitch * 0.502) * LFNoise2.kr(17).range(0.5, 3.6)) +
			(SinOsc.ar(pitch * 1.498 * [1.008, 1][i]) * 0.4)
	} ! 2;
	tone = tone * LFNoise2.kr(XLine.kr(8, 46, 1.1)).range(0.15, 1) * EnvGen.ar(Env([0, 0.7, 0.5, 0], [0.04, 0.4, 0.9], [1, 0, -2]));
	sparks = { Mix.fill(5, { |k|
		var trig = Dust.ar(XLine.kr(9, 26, 1.0));
		SinOsc.ar(TExpRand.ar(1400 + (k * 500), 5200 + (k * 700), trig)) * EnvGen.ar(Env([0, 1, 0], [0.004, 0.045], -3), trig) * 0.16
	}) } ! 2;
	sparks = sparks * EnvGen.ar(Env([0, 1, 1, 0], [0.1, 0.7, 0.7]));
	low = SinOsc.ar(XLine.ar(150, 55, 0.5)) * EnvGen.ar(Env([0, 0.5, 0], [0.02, 0.5], [0, -3]));
	sig = (tone + sparks + low).tanh;
	sig = FreeVerb2.ar(sig[0], sig[1], 0.3, 0.8, 0.35) * EnvGen.kr(Env.linen(0, 1.6, 0.5), doneAction: 2);
	Out.ar(0, Mix(LeakDC.ar(sig)) * 0.5 ! 2);
});

// Hums of what is made of light: a chord of beating tones, a sweep through them (`turn` times
// a second) and static (`buzz`).
def.(\light, {
	var f = \freq.ir(110), dur = \dur.ir(8), tones, sweep, static, sig;
	RandSeed.ir(1, \seed.ir(1));
	tones = Mix([1, 1.004, 1.5, 2.006, 2.994].collect { |ratio, k|
		SinOsc.ar(f * ratio, SinOsc.ar(f * ratio * 0.5) * LFNoise2.kr(0.6).range(0.2, 1.3)) * [0.5, 0.45, 0.3, 0.2, 0.12][k] * LFNoise2.kr(0.9).range(0.6, 1)
	});
	sweep = LFSaw.ar(f * [1, 1.007, 2.01]).sum * 0.3;
	sweep = RLPF.ar(sweep, SinOsc.kr(\turn.ir(0.5)).exprange(260, \high.ir(2200)), 0.35) * \sweep.ir(0.6);
	static = HPF.ar(Pulse.ar(LFNoise0.kr(40).exprange(90, 130), 0.1), \hiss.ir(2200)) * LFNoise2.kr(14).range(0.1, 1) * \buzz.ir(0.1);
	static = static + (Decay2.ar(Dust.ar(16), 0.0005, 0.006) * Pulse.ar(700) * \buzz.ir(0.1) * 1.5);
	sig = tones + sweep + static;
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0.01, dur, 0.1), doneAction: 2) ! 2);
});

// Flesh meeting a ray.
def.(\sizzle, {
	var buzz, spit, sig;
	RandSeed.ir(1, \seed.ir(1));
	buzz = RLPF.ar(Pulse.ar(LFNoise1.kr(30).range(95, 150), 0.2), XLine.kr(5200, 1100, 0.3), 0.4) * LFNoise1.kr(60).range(0.2, 1);
	spit = BPF.ar(Decay2.ar(Dust.ar(420), 0.0005, 0.006) * WhiteNoise.ar, 4200, 0.8) * 2.5;
	sig = (buzz + spit) * EnvGen.ar(Env([0, 1, 0], [0.01, 0.34], [0, -3]), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig.tanh) ! 2);
});

// A steady, dark drone with air moving through it.
def.(\drone, {
	var f = \freq.ir(50), low, growl, air, sig;
	RandSeed.ir(1, \seed.ir(1));
	low = Mix(SinOsc.ar(f * [1, 1.006, 2.003] * LFNoise2.kr(0.4 ! 3).range(0.995, 1.005), 0, [0.6, 0.5, 0.18]));
	growl = LPF.ar(LFSaw.ar(f * [1, 1.011]).sum * LFNoise2.kr(5).range(0.4, 1), LFNoise2.kr(0.7).exprange(180, 520)) * \growl.ir(0.4);
	air = BPF.ar(PinkNoise.ar, LFNoise2.kr(0.8).exprange(\air.ir(500), \air.ir(500) * 2.8), 0.5) * \airAmp.ir(1.2);
	air = air * LFNoise2.kr(1.7).range(0.5, 1);
	sig = (low + growl + air) * 0.6;
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0.01, \dur.ir(8), 0.1), doneAction: 2) ! 2);
});

// Anything that knocks or steps on something: a dull knock of noise with a falling thump, a
// little grit, short wide resonances of what was hit, and the first echoes off the walls.
def.(\hit, {
	var knock, thump, grit, body, sig, echo;
	RandSeed.ir(1, \seed.ir(1));
	knock = LPF.ar(HPF.ar(PinkNoise.ar, \high.ir(90)), \low.ir(900)) *
		EnvGen.ar(Env([0, 1, 0], [\attack.ir(0.0015), \decay.ir(0.05)], [0, -4])) * \knock.ir(1) * 2;
	thump = SinOsc.ar(XLine.ar(\freq.ir(95) * 1.5, \freq.ir(95) * 0.7, 0.06)) *
		EnvGen.ar(Env([0, 1, 0], [0.002, \boom.ir(0.07)], [0, -4])) * \thump.ir(0.5);
	grit = BPF.ar(WhiteNoise.ar * LFNoise1.ar(900).range(0.3, 1), \gritFreq.ir(2600), 0.8) *
		EnvGen.ar(Env([0, 1, 0], [\gritRise.ir(0.004), \gritTime.ir(0.05)], [1, -4])) * \grit.ir(0.15);
	body = WhiteNoise.ar * EnvGen.ar(Env([0, 1, 0], [0.0008, \ring.ir(0.05)], [0, -5]));
	body = Mix(BPF.ar(body, \bands.ir([420, 980, 1700, 2900]), \wide.ir(0.12)) * [1, 0.7, 0.45, 0.25]) * \body.ir(0.5) * 3;
	sig = (knock + thump + grit + body).softclip;
	echo = LPF.ar(Mix(DelayN.ar(sig, 0.08, [0.013, 0.023, 0.041, 0.067]) * [0.5, 0.4, 0.3, 0.2]), 1600);
	sig = sig + (echo * \echo.ir(0.3));
	sig = FreeVerb.ar(sig, \room.ir(0.07), 0.5, 0.8) * EnvGen.kr(Env.linen(0, \dur.ir(0.5), 0.2), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) ! 2);
});

// Noise swept through a band, with an optional low sweep under it: hisses and rushes.
def.(\rush, {
	var dur = \dur.ir(0.5), noise, low, sig;
	RandSeed.ir(1, \seed.ir(1));
	noise = BPF.ar(PinkNoise.ar, XLine.kr(\from.ir(400), \to.ir(2000), dur), \wide.ir(0.6)) * 3;
	noise = noise * EnvGen.ar(Env([0, 1, 0], [dur * \peak.ir(0.4), dur * (1 - \peak.ir(0.4))], [2, -3]));
	low = SinOsc.ar(XLine.ar(\lowFrom.ir(60), \lowTo.ir(120), dur));
	low = (low * EnvGen.ar(Env([0, 1, 0], [dur * 0.15, dur * 0.85], [1, -3])) * 1.6).tanh * \sub.ir(0);
	sig = ((noise * \air.ir(1)) + low).tanh;
	sig = FreeVerb.ar(sig, \room.ir(0.2), 0.7, 0.6) * EnvGen.kr(Env.linen(0, dur + 0.1, 0.5), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) * \amp.ir(1) ! 2);
});

// A soft tone that swells in, for what the machines answer with.
def.(\soft, {
	var f = \freq.ir(440), sig, env;
	RandSeed.ir(1, \seed.ir(1));
	env = EnvGen.ar(Env([0, 1, 0], [\rise.ir(0.04), \ring.ir(1.2)], [2, -3]), doneAction: 2);
	sig = Mix(SinOsc.ar(f * [0.998, 1.002, 0.5], 0, [0.5, 0.5, 0.35]));
	sig = sig + (BPF.ar(PinkNoise.ar, f * 2, 0.12) * 0.7);
	sig = LPF.ar(sig, f * 3) * env * \amp.ir(0.1);
	Out.ar(\out.ir(0), Pan2.ar(sig, \pan.ir(0)));
});

// A metal ball rolling on tile: rumble with a fine grain on it.
def.(\roll, {
	var rumble, grain, sig;
	RandSeed.ir(1, \seed.ir(1));
	rumble = HPF.ar(LPF.ar(BrownNoise.ar, 320), 60) * LFNoise2.kr(8).range(0.45, 1);
	grain = Decay2.ar(Dust.ar(LFNoise2.kr(4).range(70, 190)), 0.0008, 0.008) * PinkNoise.ar;
	grain = BPF.ar(grain, [620, 1350, 2400], 0.5).sum * 2.4;
	sig = (rumble * 0.9) + grain;
	Out.ar(0, sig * EnvGen.kr(Env.linen(0.01, \dur.ir(6), 0.1), doneAction: 2) ! 2);
});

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

// The rooms: ventilation, a low structure hum and something heavy settling far away.
def.(\room, {
	var air, hum, far, sig;
	RandSeed.ir(1, \seed.ir(1));
	air = { BPF.ar(PinkNoise.ar, LFNoise2.kr(0.13).range(240, 460), 1.2) + (HPF.ar(LPF.ar(BrownNoise.ar, 160), 45) * 0.4) } ! 2;
	hum = SinOsc.ar([49, 49.13]) * 0.16 + (SinOsc.ar([98.2, 98]) * 0.04 * LFNoise2.kr(0.2).range(0.3, 1));
	far = LPF.ar(Decay2.ar(Dust.ar(0.1), 0.05, 0.7) * BrownNoise.ar, 210) * 5;
	far = Pan2.ar(far, LFNoise1.kr(0.3));
	far = FreeVerb2.ar(far[0], far[1], 0.85, 0.95, 0.5);
	sig = (air * 0.9) + (hum * 0.6) + far;
	Out.ar(0, sig * EnvGen.kr(Env.linen(0.01, \dur.ir(36), 0.1), doneAction: 2));
});

// The door's drive: a geared whir that settles on a heavy stop.
def.(\door, {
	var dur = \dur.ir(0.9), drive, gears, seal, stop, sig, pitch;
	RandSeed.ir(1, \seed.ir(1));
	pitch = EnvGen.kr(Env([\from.ir(55), \to.ir(88), \to.ir(88) * 0.9], [0.18, dur - 0.18], \exp));
	drive = LPF.ar(VarSaw.ar(pitch * [1, 1.007, 2.01], 0, 0.35).sum * 0.35, 1100);
	gears = BPF.ar(Impulse.ar(pitch * 0.45) * 3, 1500, 0.4) + (BPF.ar(PinkNoise.ar, pitch * 14, 0.3) * 0.7);
	sig = (drive + gears) * EnvGen.ar(Env([0, 1, 0.8, 0], [0.06, dur - 0.14, 0.08]));
	seal = BPF.ar(WhiteNoise.ar, XLine.kr(5200, 1500, 0.3), 0.6) * EnvGen.ar(Env.perc(0.01, 0.3)) * 0.5;
	stop = EnvGen.ar(Env([0, 0, 1, 0], [dur - 0.06, 0.003, 0.25], [0, 0, -4]));
	stop = (SinOsc.ar(62) + (LPF.ar(PinkNoise.ar, 900) * 0.8)) * stop * 1.2;
	sig = FreeVerb.ar((sig + seal + stop).softclip, 0.2, 0.7, 0.5);
	Out.ar(0, sig * EnvGen.kr(Env.linen(0, dur + 0.4, 0.5), doneAction: 2) ! 2);
});

// Thick liquid thrown back: a rubbery tone that leaps up and settles, with a wet edge.
def.(\spring, {
	var up = \tone.ir(1), pitch, sig, wet;
	RandSeed.ir(1, \seed.ir(1));
	pitch = EnvGen.ar(Env([85, 250, 165] * up, [0.11, 0.4], [2, -3])) * (1 + (SinOsc.kr(XLine.kr(19, 8, 0.5)) * XLine.kr(0.14, 0.004, 0.5)));
	sig = SinOsc.ar(pitch, SinOsc.ar(pitch * 0.5) * 0.8) + (LFTri.ar(pitch * 0.5) * 0.4);
	sig = sig * EnvGen.ar(Env([0, 0.8, 0], [0.02, 0.5], [1, -3]));
	wet = BPF.ar(PinkNoise.ar, EnvGen.kr(Env([500, 1500, 700], [0.09, 0.2])), 0.5) * EnvGen.ar(Env([0, 1.2, 0], [0.02, 0.2], [1, -3]));
	sig = FreeVerb.ar((sig + wet).tanh, 0.12, 0.5, 0.7) * EnvGen.kr(Env.linen(0, 0.7, 0.2), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) ! 2);
});

// Thick liquid hitting something: a wet slap, and blobs that pull loose after it.
def.(\slap, {
	var size = \size.ir(1), slap, blobs, sig;
	RandSeed.ir(1, \seed.ir(1));
	slap = LPF.ar(HPF.ar(PinkNoise.ar, 130), EnvGen.kr(Env([2300, 420], [0.09], \exp)) / size);
	slap = slap * EnvGen.ar(Env([0, 1, 0], [0.004, 0.13], [0, -4])) * 2.4;
	blobs = Mix.fill(3, { |k|
		var at = 0.02 + (k * 0.035) + Rand(0, 0.02);
		var base = Rand(190, 420) / size;
		SinOsc.ar(EnvGen.ar(Env([base, base, base * 1.9], [at, 0.06], 2))) * EnvGen.ar(Env([0, 0, 1, 0], [at, 0.008, 0.055], [0, 1, -3])) * 0.3
	});
	sig = FreeVerb.ar((slap + blobs).tanh, 0.08, 0.4, 0.8) * EnvGen.kr(Env.linen(0, 0.35, 0.15), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) * \amp.ir(1) ! 2);
});

// Gel that pours and lands: many small blobs over a thick, low flow.
def.(\pour, {
	var flow, blobs, sig;
	RandSeed.ir(1, \seed.ir(1));
	flow = LPF.ar(PinkNoise.ar, LFNoise2.kr(5).range(300, 750)) * LFNoise2.kr(9).range(0.4, 1) * 1.2;
	blobs = Mix.fill(6, { |k|
		var trig = Dust.kr(3.2);
		var base = TExpRand.kr(170, 480, trig);
		SinOsc.ar(base * (1 + (EnvGen.kr(Env([0, 1], [0.07], 2), trig) * 0.8))) * EnvGen.ar(Env([0, 1, 0], [0.006, 0.07], [1, -3]), trig) * 0.3
	});
	sig = (flow + blobs) * 0.6;
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0.01, \dur.ir(7), 0.1), doneAction: 2) ! 2);
});

// A sentry's voice: a narrow reed that slides from one note to the next, then stops.
def.(\reed, {
	var dur = \dur.ir(0.2), pitch, sig;
	RandSeed.ir(1, \seed.ir(1));
	pitch = XLine.ar(\from.ir(300), \to.ir(450), dur);
	sig = VarSaw.ar(pitch * [1, 1.004], 0, 0.3).sum + (SinOsc.ar(pitch * 0.5) * 0.7);
	sig = RLPF.ar(sig, (pitch * 4).clip(200, 3200), 0.6) * EnvGen.ar(Env([0, 1, 0.8, 0], [0.015, dur * 0.8, 0.06], [1, 0, -3]));
	sig = FreeVerb.ar(sig.tanh * 0.6, 0.14, 0.5, 0.6) * EnvGen.kr(Env.linen(0, dur + 0.08, 0.25), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) * \amp.ir(1) ! 2);
});

// One of its bolts: a short thud of air with a little charge on it.
def.(\bolt, {
	var up = \tone.ir(1), pitch, sig, air;
	RandSeed.ir(1, \seed.ir(1));
	pitch = XLine.ar(520 * up, 130 * up, 0.07);
	sig = (SinOsc.ar(pitch, SinOsc.ar(pitch * 0.71) * 1.5) + (LFTri.ar(pitch * 0.5) * 0.6)) * EnvGen.ar(Env([0, 1, 0], [0.002, 0.085], [0, -4]));
	air = LPF.ar(HPF.ar(PinkNoise.ar, 250), 2400) * EnvGen.ar(Env([0, 1.4, 0], [0.002, 0.05], [0, -4]));
	sig = FreeVerb.ar((sig + air).tanh, 0.1, 0.5, 0.7) * EnvGen.kr(Env.linen(0, 0.16, 0.12), doneAction: 2);
	Out.ar(0, LeakDC.ar(sig) ! 2);
});

def.(\platform, {
	var sig;
	RandSeed.ir(1, \seed.ir(1));
	sig = Mix.fill(4, { |i| SinOsc.ar(73.4 * [1, 1.5, 2.01, 3.98][i] + LFNoise2.kr(0.5, 0.25), 0, [0.6, 0.35, 0.25, 0.06][i]) });
	sig = sig + (BPF.ar(PinkNoise.ar, 900 + LFNoise2.kr(0.8, 200), 0.5) * 0.35);
	Out.ar(0, sig * EnvGen.kr(Env.linen(0.01, \dur.ir(6), 0.1), doneAction: 2) ! 2);
});

// Deep, muddy water: slow swells, laps against the walls and now and then a bubble.
def.(\mire, {
	var swell, laps, bubbles, sig;
	RandSeed.ir(1, \seed.ir(1));
	swell = LPF.ar(HPF.ar(BrownNoise.ar, 50), LFNoise2.kr(0.4).exprange(170, 420)) * LFNoise2.kr(0.5).range(0.5, 1) * 1.4;
	laps = Mix.fill(3, { |i|
		var lap = LFNoise2.kr(0.9 + (i * 0.3)).range(-0.5, 1).max(0).squared;
		BPF.ar(PinkNoise.ar, lap.linexp(0, 1, 300, 1000 + (i * 250)), 0.7) * lap * 2
	});
	bubbles = Mix.fill(3, { |i|
		var trig = Dust.kr(0.8), pitch = TExpRand.kr(130, 320, trig);
		SinOsc.ar(pitch * (1 + EnvGen.kr(Env([0, 0, 0.7], [0.001, 0.12], 2), trig))) * EnvGen.kr(Env([0, 1, 0], [0.02, 0.1], [2, -3]), trig) * 0.14
	});
	sig = LPF.ar(swell + laps + bubbles, 2400);
	sig = FreeVerb.ar(sig, 0.2, 0.8, 0.5);
	Out.ar(0, LeakDC.ar(sig) * EnvGen.kr(Env.linen(0.01, \dur.ir(9), 0.1), doneAction: 2) ! 2);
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

// Music voices.
def.(\pad, {
	var f = \freq.ir(220), dur = \dur.ir(16), env, sig;
	RandSeed.ir(1, \seed.ir(1));
	env = EnvGen.kr(Env([0, 1, 0.8, 0], [dur * 0.35, dur * 0.4, dur * 0.4], [2, 0, -2]), doneAction: 2);
	sig = { Mix.fill(3, { VarSaw.ar(f * LFNoise2.kr(0.3).range(0.996, 1.004), Rand(0, 1), LFNoise2.kr(0.2).range(0.35, 0.65)) }) } ! 2;
	sig = LPF.ar(sig, f * LFNoise2.kr(0.15).range(1.5, 4) + 120) * env * \amp.ir(0.06);
	Out.ar(\out.ir(0), sig);
});

def.(\pulse, {
	var f = \freq.ir(55), sig;
	sig = LPF.ar(SinOsc.ar(f) + (VarSaw.ar(f, 0, 0.5) * 0.25), 320) + (\seed.ir(1) * 0);
	sig = sig * EnvGen.ar(Env.perc(0.02, 1.1, 1, -3), doneAction: 2) * \amp.ir(0.2);
	Out.ar(\out.ir(0), sig ! 2);
});

// Adds the hall to what the music voices wrote to its bus.
def.(\hall, {
	var in = In.ar(20, 2), wet;
	wet = FreeVerb2.ar(HPF.ar(in[0], 120), HPF.ar(in[1], 120), 1, 0.94, 0.4);
	Out.ar(0, (in * 0.7 + (wet * 0.65)) * EnvGen.kr(Env.linen(0, \dur.ir(70), 1), doneAction: 2) + (\seed.ir(1) * 0));
});

// --- Portal scenes: rifts and the caster ---------------------------------------------

[["a", 1.08], ["b", 0.92]].do { |rift|
	3.do { |i|
		sound.("cast_" ++ rift[0] ++ (i + 1), 1.4, 0.6, { |t| play.(t, \cast, [\tone, rift[1] * [1, 1.05, 0.96][i]]) }, \shot, 2);
	};
	sound.("rift_open_" ++ rift[0], 2.1, 0.65, { |t| play.(t, \unfold, [\tone, rift[1]]) });
	sound.("rift_hum_" ++ rift[0], 8, 0.45, { |t|
		play.(t, \drone, [\freq, 48 * rift[1], \air, 520 * rift[1], \dur, 9.6]);
	}, \xfade, 1, 1.2);
};
sound.("rift_close", 1.2, 0.8, { |t| play.(t, \fold, []) });
3.do { |i| sound.("fizzle_" ++ (i + 1), 0.95, 0.75, { |t| play.(t, \fizzle, []) }) };
3.do { |i| sound.("passage_" ++ (i + 1), 1.7, 0.85, { |t| play.(t, \passage, [\dir, [1, -1, 0.5][i], \tone, [1, 1.122, 0.891][i]]) }, \shot, 2) };

// Picked up: a rush pulls it in and it locks with a clunk. Let go: the lock opens.
sound.("grab", 0.8, 0.75, { |t|
	play.(t, \rush, [\dur, 0.22, \from, 350, \to, 2300, \peak, 0.75, \lowFrom, 55, \lowTo, 150, \sub, 0.7, \room, 0.12]);
	hit.(t + 0.17, [\freq, 105, \thump, 0.9, \boom, 0.11, \low, 1500, \decay, 0.04, \grit, 0.25, \gritFreq, 3200,
		\gritTime, 0.02, \bands, [310, 690, 1240, 2300], \ring, 0.05, \body, 0.5]);
});
sound.("drop", 0.7, 0.65, { |t|
	hit.(t, [\freq, 130, \thump, 0.6, \boom, 0.06, \low, 1900, \decay, 0.025, \grit, 0.3, \gritFreq, 3600, \gritTime, 0.02]);
	play.(t + 0.02, \rush, [\dur, 0.28, \from, 1700, \to, 260, \peak, 0.15, \lowFrom, 120, \lowTo, 48, \sub, 0.6, \air, 0.7, \room, 0.12]);
});
sound.("deny", 0.45, 0.5, { |t|
	[0, 0.11].do { |at| hit.(t + at, [\freq, 88, \thump, 0.8, \boom, 0.06, \low, 520, \decay, 0.05, \grit, 0.03, \body, 0.1, \echo, 0.1]) };
});
sound.("hold_loop", 6, 0.4, { |t|
	play.(t, \drone, [\freq, 62, \air, 900, \airAmp, 0.9, \growl, 0.7, \dur, 7.2]);
}, \xfade, 1, 1);

// --- Portal scenes: the body ---------------------------------------------------------

// The heel comes down, then the sole rolls over and scuffs a little.
6.do { |i|
	var v = rrand(0.9, 1.12);
	var toe = rrand(0.075, 0.1);
	sound.("step_ceramic_" ++ (i + 1), 0.42, 0.5, { |t|
		hit.(t, [\freq, 92 * v, \thump, 0.45, \boom, 0.05, \low, 1250 * v, \high, 120, \decay, 0.032, \grit, 0.1,
			\gritFreq, 2700 * v, \gritTime, 0.022, \bands, [480, 1150, 1900, 3100] * v, \ring, 0.02, \body, 0.25, \wide, 0.3, \echo, 0.4]);
		hit.(t + toe, [\freq, 120 * v, \thump, 0.1, \low, 1500 * v, \high, 250, \decay, 0.04, \attack, 0.006, \knock, 0.35,
			\grit, 0.09, \gritFreq, 3300 * v, \gritRise, 0.012, \gritTime, 0.045, \body, 0.06, \wide, 0.4, \echo, 0.4]);
	});
	sound.("step_stone_" ++ (i + 1), 0.42, 0.5, { |t|
		hit.(t, [\freq, 78 * v, \thump, 0.55, \boom, 0.06, \low, 780 * v, \high, 70, \decay, 0.045, \grit, 0.14,
			\gritFreq, 1800 * v, \gritTime, 0.04, \body, 0.08, \wide, 0.4, \echo, 0.3]);
		hit.(t + toe, [\thump, 0.05, \low, 1000 * v, \high, 200, \decay, 0.05, \attack, 0.008, \knock, 0.35,
			\grit, 0.22, \gritFreq, 2100 * v, \gritRise, 0.015, \gritTime, 0.07, \body, 0.02, \echo, 0.3]);
	});
	sound.("step_metal_" ++ (i + 1), 0.5, 0.5, { |t|
		hit.(t, [\freq, 84 * v, \thump, 0.5, \boom, 0.06, \low, 1000 * v, \high, 90, \decay, 0.035, \grit, 0.07,
			\gritFreq, 2500 * v, \gritTime, 0.02, \bands, [215, 470, 810, 1450] * v, \ring, 0.085, \body, 0.6, \wide, 0.09,
			\echo, 0.5, \room, 0.1]);
		hit.(t + toe, [\thump, 0.06, \low, 1200 * v, \high, 200, \decay, 0.035, \attack, 0.006, \knock, 0.25, \grit, 0.06,
			\gritFreq, 2900 * v, \gritRise, 0.01, \gritTime, 0.035, \bands, [260, 560, 930, 1600] * v, \ring, 0.05, \body, 0.2]);
	});
};
4.do { |i|
	var v = rrand(0.93, 1.08);
	sound.("step_light_" ++ (i + 1), 0.6, 0.5, { |t|
		hit.(t, [\freq, 110 * v, \thump, 0.5, \boom, 0.09, \low, 620, \decay, 0.04, \grit, 0.03, \body, 0.06, \echo, 0.2]);
		play.(t, \rush, [\dur, 0.26, \from, 1900 * v, \to, 900 * v, \peak, 0.08, \wide, 0.25, \air, 0.35, \lowFrom, 190 * v,
			\lowTo, 120 * v, \sub, 0.14, \room, 0.3]);
	});
};
2.do { |i|
	var v = [1, 0.93][i];
	sound.("jump_" ++ (i + 1), 0.45, 0.4, { |t|
		hit.(t, [\freq, 100 * v, \thump, 0.25, \low, 1100, \attack, 0.01, \decay, 0.09, \grit, 0.2, \gritFreq, 2000 * v,
			\gritRise, 0.02, \gritTime, 0.09, \body, 0.04]);
	});
	sound.("bump_" ++ (i + 1), 0.45, 0.55, { |t|
		hit.(t, [\freq, 84 * v, \thump, 0.9, \boom, 0.12, \low, 700, \decay, 0.07, \grit, 0.08, \gritFreq, 1500, \body, 0.08]);
	});
};
3.do { |i|
	var v = [1, 0.93, 1.06][i];
	sound.("land_" ++ (i + 1), 0.8, 0.8, { |t|
		hit.(t, [\freq, 66 * v, \thump, 1.2, \boom, 0.2, \low, 950 * v, \high, 50, \decay, 0.11, \grit, 0.22, \gritFreq, 1900,
			\gritTime, 0.1, \body, 0.12, \echo, 0.5, \room, 0.14, \dur, 0.7]);
		hit.(t + 0.06, [\thump, 0.2, \low, 1300, \attack, 0.008, \decay, 0.07, \knock, 0.4, \grit, 0.16, \gritRise, 0.02, \gritTime, 0.1, \body, 0.04]);
	});
};
sound.("respawn", 2.2, 0.6, { |t|
	play.(t, \rush, [\dur, 1.1, \from, 260, \to, 2600, \peak, 0.7, \lowFrom, 40, \lowTo, 95, \sub, 0.5, \air, 0.6, \room, 0.4]);
	[50, 57, 62].do { |n, i| soft.(t + 0.25 + (i * 0.1), n, 0.3, 1.3, 0, 0.3) };
});

// --- Portal scenes: things -----------------------------------------------------------

4.do { |i|
	var v = [1, 0.93, 1.07, 1.14][i];
	sound.("block_" ++ (i + 1), 0.6, 0.8, { |t|
		hit.(t, [\freq, 96 * v, \thump, 0.85, \boom, 0.1, \low, 1900 * v, \decay, 0.045, \grit, 0.16, \gritFreq, 2400 * v,
			\gritTime, 0.03, \bands, [230, 420, 760, 1300] * v, \ring, 0.06, \body, 0.6, \wide, 0.2, \echo, 0.5, \room, 0.12]);
	});
	sound.("ball_" ++ (i + 1), 0.9, 0.75, { |t|
		hit.(t, [\freq, 118 * v, \thump, 0.6, \boom, 0.09, \low, 3200 * v, \decay, 0.022, \grit, 0.2, \gritFreq, 4200 * v,
			\gritTime, 0.012, \bands, [540, 1290, 2210, 3700] * v, \ring, 0.2, \body, 0.75, \wide, 0.045, \echo, 0.45,
			\room, 0.14, \dur, 0.75]);
	});
};
sound.("ball_roll", 5, 0.5, { |t| play.(t, \roll, [\dur, 6.2]) }, \xfade, 1, 1);
sound.("door_open", 1.5, 0.75, { |t| play.(t, \door, [\dur, 0.75, \from, 50, \to, 92]) });
sound.("door_close", 2.2, 0.75, { |t| play.(t, \door, [\dur, 1.45, \from, 84, \to, 58]) });
sound.("plate_down", 1.1, 0.7, { |t|
	hit.(t, [\freq, 74, \thump, 1, \boom, 0.15, \low, 1300, \decay, 0.07, \grit, 0.2, \gritFreq, 2200, \bands, [180, 340, 620, 1100],
		\ring, 0.09, \body, 0.5, \wide, 0.15]);
	soft.(t + 0.09, 57, 0.28, 0.5);
	soft.(t + 0.17, 64, 0.28, 0.6);
});
sound.("plate_up", 1.1, 0.6, { |t|
	hit.(t, [\freq, 98, \thump, 0.6, \boom, 0.09, \low, 1700, \decay, 0.05, \grit, 0.2, \gritFreq, 2700, \bands, [240, 450, 800, 1400],
		\ring, 0.06, \body, 0.4, \wide, 0.2]);
	soft.(t + 0.07, 64, 0.22, 0.5);
	soft.(t + 0.15, 57, 0.22, 0.6);
});
sound.("button", 0.9, 0.7, { |t|
	hit.(t, [\freq, 125, \thump, 0.6, \boom, 0.05, \low, 2600, \decay, 0.018, \grit, 0.35, \gritFreq, 3000, \gritTime, 0.012,
		\bands, [380, 800, 1500, 2600], \ring, 0.03, \body, 0.5, \wide, 0.2]);
	hit.(t + 0.1, [\freq, 160, \thump, 0.25, \boom, 0.03, \low, 3200, \decay, 0.012, \knock, 0.5, \grit, 0.3, \gritFreq, 3800, \gritTime, 0.01]);
	soft.(t + 0.06, 62, 0.22, 0.5);
});

// A dispenser: blades spring open, the cube falls out in a puff of air, the next one is
// wound down and the blades slide shut.
sound.("hatch_open", 0.9, 0.7, { |t|
	play.(t, \door, [\dur, 0.28, \from, 90, \to, 190]);
	6.do { |i| hit.(t + 0.02 + (i * 0.026), [\freq, 150 + (i * 14), \thump, 0.12, \low, 3000, \decay, 0.012, \knock, 0.4,
		\grit, 0.25, \gritFreq, 3400 + (i * 200), \gritTime, 0.012, \bands, [420, 900, 1700, 2900] * (1 + (i * 0.04)),
		\ring, 0.04, \body, 0.35, \wide, 0.1]) };
});
sound.("cube_drop", 0.9, 0.7, { |t|
	play.(t, \rush, [\dur, 0.4, \from, 2600, \to, 420, \peak, 0.08, \wide, 0.8, \air, 0.6, \lowFrom, 170, \lowTo, 62, \sub, 0.6, \room, 0.2]);
	soft.(t, 69, 0.2, 0.35);
	soft.(t + 0.07, 62, 0.22, 0.5);
});
sound.("feed", 1.2, 0.55, { |t|
	play.(t, \door, [\dur, 0.6, \from, 70, \to, 128]);
	hit.(t + 0.6, [\freq, 112, \thump, 0.5, \boom, 0.07, \low, 1500, \decay, 0.03, \bands, [300, 640, 1200, 2100], \ring, 0.06, \body, 0.4]);
});
sound.("hatch_close", 0.9, 0.6, { |t|
	play.(t, \door, [\dur, 0.3, \from, 170, \to, 95]);
	hit.(t + 0.29, [\freq, 96, \thump, 0.8, \boom, 0.08, \low, 1700, \decay, 0.03, \grit, 0.2, \bands, [260, 520, 980, 1800],
		\ring, 0.07, \body, 0.55, \wide, 0.12]);
});
sound.("launch", 1.4, 0.85, { |t|
	hit.(t, [\freq, 70, \thump, 1.3, \boom, 0.2, \low, 1500, \decay, 0.06, \grit, 0.25, \body, 0.2, \room, 0.15]);
	play.(t, \rush, [\dur, 0.75, \from, 300, \to, 3400, \peak, 0.22, \wide, 0.9, \lowFrom, 42, \lowTo, 165, \sub, 0.9, \room, 0.3]);
});
3.do { |i|
	var v = [1, 1.08, 0.93][i];
	sound.("gel_bounce_" ++ (i + 1), 0.9, 0.75, { |t|
		hit.(t, [\freq, 74 * v, \thump, 1.0, \boom, 0.12, \low, 620, \decay, 0.05, \grit, 0.04, \body, 0.05]);
		play.(t, \spring, [\tone, v]);
	});
};

// Things made of light, and what works with them.
3.do { |i| sound.("dissolve_" ++ (i + 1), 2.2, 0.75, { |t| play.(t, \dissolve, []) }) };
sound.("field_pass", 1.1, 0.5, { |t|
	play.(t, \passage, [\dir, 0.3, \tone, 1.8]);
});
sound.("ray_hit", 0.45, 0.6, { |t| play.(t, \sizzle, []) });
sound.("receiver_on", 1.5, 0.65, { |t|
	[50, 57, 62, 69].do { |n, i| play.(t + (i * 0.07), \step, [\freq, n.midicps, \hold, 0.1 + (i * 0.05), \bright, 0.5 + (i * 0.2), \amp, 0.2]) };
	soft.(t + 0.2, 74, 0.2, 0.9);
});
sound.("receiver_off", 1.2, 0.55, { |t|
	[62, 57, 50].do { |n, i| play.(t + (i * 0.08), \step, [\freq, n.midicps, \hold, 0.09, \bright, 0.6 - (i * 0.17), \amp, 0.2]) };
});
sound.("field_loop", 7, 0.4, { |t|
	play.(t, \light, [\freq, 146.8, \turn, 2 / 7, \sweep, 0.25, \high, 1800, \buzz, 0.07, \hiss, 3600, \dur, 8.4]);
}, \xfade, 1, 1);
sound.("ray_loop", 5, 0.4, { |t|
	play.(t, \light, [\freq, 110, \turn, 6, \sweep, 0.9, \high, 3200, \buzz, 0.28, \hiss, 2000, \dur, 6.4]);
}, \xfade, 1, 1);
sound.("stream_loop", 8, 0.5, { |t|
	play.(t, \light, [\freq, 73.4, \turn, 0.75, \sweep, 1.1, \high, 1500, \buzz, 0.015, \dur, 9.4]);
	play.(t, \light, [\freq, 110.2, \turn, 0.375, \sweep, 0.5, \high, 900, \buzz, 0, \dur, 9.4]);
}, \xfade, 1, 1);

// A chamber solved, and flings: quick phrases with echoes, longer the faster it goes. All
// fit over the music.
~phrase = { |t, notes, step, bright|
	notes.do { |note, i|
		var open = i.linlin(0, notes.size, 0.5, 1.5) * bright;
		if(note.notNil) {
			play.(t + (i * step), \step, [\freq, note.midicps, \hold, step * 0.55, \bright, open, \amp, 0.3, \pan, 0.2.rand2]);
			3.do { |k|
				play.(t + (i * step) + ((k + 1) * step * 3), \step, [\freq, note.midicps, \hold, step * 0.4,
					\bright, open * (0.6 ** (k + 1)), \amp, 0.3 * (0.42 ** (k + 1)), \pan, [-0.7, 0.7, -0.5][k]]);
			};
		};
	};
};
sound.("fling_1", 2.2, 0.6, { |t| ~phrase.(t, [50, 57, 62, 64, 69], 0.1, 0.75) }, \shot, 2);
sound.("fling_2", 2.8, 0.65, { |t| ~phrase.(t, [50, 57, 62, nil, 64, 69, nil, 74, 76], 0.095, 1) }, \shot, 2);
sound.("fling_3", 3.4, 0.7, { |t| ~phrase.(t, [38, 50, 57, 62, 64, nil, 69, 62, 69, 74, nil, 76, 81], 0.09, 1.25) }, \shot, 2);
sound.("solved", 3.2, 0.65, { |t|
	~phrase.(t, [57, 62, 64, 69, nil, 74], 0.11, 0.7);
	[50, 57, 62, 69].do { |n, i| soft.(t + 0.5, n, 0.2, 2.0, i.linlin(0, 3, -0.5, 0.5), 0.2) };
}, \shot, 2);
seed = seed + 5; // A sound that is gone used these: the ones after it stay the same.
sound.("beacon", 4.5, 0.75, { |t|
	play.(t, \rush, [\dur, 1.6, \from, 300, \to, 3800, \peak, 0.6, \air, 0.5, \lowFrom, 40, \lowTo, 80, \sub, 0.6, \room, 0.5]);
	[50, 57, 62, 66, 69, 74].do { |n, i| soft.(t + (i * 0.16), n, 0.24, 2.8, i.linlin(0, 5, -0.6, 0.6), 0.15) };
}, \shot, 2);
sound.("platform_loop", 6, 0.45, { |t| play.(t, \platform, [\dur, 7.2]) }, \xfade, 1, 1);
sound.("hazard_loop", 9, 0.5, { |t| play.(t, \mire, [\dur, 10.8]) }, \xfade, 1, 1.5);
sound.("updraft_loop", 8, 0.6, { |t| play.(t, \wind, [\dur, 11]) }, \xfade, 1, 2);
sound.("bridge_loop", 7, 0.45, { |t|
	play.(t, \drone, [\freq, 73, \air, 1500, \airAmp, 1.4, \growl, 0.25, \dur, 8.4]);
}, \xfade, 1, 1);

// --- Portal scenes: wind, the rooms and the music ------------------------------------

sound.("wind_loop", 9, 0.7, { |t| play.(t, \wind, [\dur, 12]) }, \xfade, 2, 2);
sound.("room_loop", 36, 0.55, { |t| play.(t, \room, [\dur, 41]) }, \xfade, 2, 4);

// Slow bars of open chords that drift, with sparse soft tones over them and, for the portal
// scenes, a pulse underneath. The last bar's tail rings over the first.
~music = { |name, level, bar, chords, beats, density|
	sound.(name, chords.size * bar, level, { |t|
		score.add([t, [\s_new, \hall, 900, 1, 0, \dur, (chords.size * bar) + 10]]);
		chords.do { |chord, index|
			var start = t + (index * bar);
			chord.do { |note, i|
				play.(start, \pad, [\freq, note.midicps, \dur, bar * 1.1, \amp, if(i == 0) { 0.1 } { 0.045 }, \out, 20]);
			};
			beats.do { |beat|
				play.(start + beat, \pulse, [\freq, chord[0].midicps, \amp, if(beat == 0) { 0.2 } { 0.11 }, \out, 20]);
			};
			(bar * 2).asInteger.do { |step|
				if(density.coin) {
					play.(start + (step * 0.5) + 0.02.rand, \soft, [\freq, (chord[1..].choose + [0, 12, 12].choose).midicps,
						\rise, rrand(0.08, 0.3), \ring, rrand(1.5, 3.5), \amp, rrand(0.02, 0.06), \pan, 0.7.rand2, \out, 20]);
				};
			};
		};
	}, \wrap, 2, 10);
};
~music.("music_loop", 0.6, 8, [[38, 57, 64, 69, 72], [43, 55, 62, 66, 74], [40, 59, 62, 67, 74], [36, 55, 64, 67, 71],
	[38, 57, 62, 67, 72], [45, 57, 60, 64, 71], [41, 57, 60, 67, 72], [43, 55, 62, 69, 71]], [0, 3, 4, 7], 0.3);
~music.("endless_loop", 0.6, 8, [[33, 52, 59, 64, 67], [36, 55, 59, 62, 67], [31, 50, 57, 62, 66], [38, 54, 57, 61, 69],
	[33, 52, 60, 64, 71], [40, 55, 59, 64, 66], [36, 52, 55, 62, 71], [31, 50, 59, 62, 69], [38, 54, 57, 64, 66], [38, 53, 57, 60, 67]],
	[0, 1.5, 4, 5.5, 7], 0.4);

// --- The main menu -------------------------------------------------------------------

folder = "Menu";
~music.("ambience_loop", 0.6, 12, [[33, 52, 57, 64, 71], [29, 53, 57, 60, 67], [36, 52, 55, 62, 67], [31, 50, 57, 59, 66]], [0], 0.2);
sound.("air_loop", 24, 0.5, { |t| play.(t, \room, [\dur, 29]) }, \xfade, 2, 4);
sound.("select", 1.6, 0.7, { |t|
	play.(t, \rush, [\dur, 0.55, \from, 500, \to, 3000, \peak, 0.3, \air, 0.6, \lowFrom, 48, \lowTo, 110, \sub, 0.7, \room, 0.4]);
	soft.(t, 57, 0.25, 0.9);
	soft.(t + 0.07, 64, 0.22, 1.0);
}, \shot, 2);

// --- The ocean -----------------------------------------------------------------------

folder = "Ocean";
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

// --- Portal scenes: gel, walkways and sentries ---------------------------------------

// These come last: a sound's seed depends on how many are before it.
folder = "PortalLab";
3.do { |i| sound.("gel_splat_" ++ (i + 1), 0.6, 0.6, { |t| play.(t, \slap, [\size, [1, 1.15, 0.88][i]]) }) };
4.do { |i|
	var v = [1, 1.1, 0.92, 1.05][i];
	sound.("step_gel_" ++ (i + 1), 0.5, 0.45, { |t|
		hit.(t, [\freq, 85 * v, \thump, 0.4, \boom, 0.06, \low, 520, \decay, 0.04, \grit, 0.02, \body, 0.04, \echo, 0.15]);
		play.(t + 0.02, \slap, [\size, 0.9 * v, \amp, 0.5]);
	});
};
sound.("gel_loop", 7, 0.5, { |t| play.(t, \pour, [\dur, 8.4]) }, \xfade, 1, 1);

// A walkway: slabs lock one after another, higher as it comes out and lower as it goes.
[["walk_out", 1], ["walk_in", -1]].do { |way|
	var rising = way[1] > 0;
	sound.(way[0], 2.2, 0.7, { |t|
		play.(t, \rush, [\dur, 1.5, \from, if(rising, 260, 900), \to, if(rising, 900, 260), \peak, 0.5, \wide, 0.7, \air, 0.5,
			\lowFrom, if(rising, 48, 92), \lowTo, if(rising, 92, 48), \sub, 0.6, \room, 0.25]);
		7.do { |i|
			hit.(t + 0.25 + (i * 0.17), [\freq, 88 + (way[1] * i * 5), \thump, 0.7, \boom, 0.07, \low, 1100, \decay, 0.03, \grit, 0.08,
				\gritFreq, 2300, \gritTime, 0.02, \bands, [240, 520, 910, 1600], \ring, 0.06, \body, 0.45, \echo, 0.4]);
		};
	});
};

// A sentry sees someone, gives up, is tipped over and goes out.
sound.("sentry_spot", 0.8, 0.55, { |t|
	hit.(t, [\freq, 120, \thump, 0.4, \boom, 0.04, \low, 1500, \decay, 0.02, \bands, [420, 900, 1500, 2300], \ring, 0.03, \body, 0.4]);
	play.(t + 0.04, \reed, [\from, 233, \to, 349, \dur, 0.11]);
	play.(t + 0.2, \reed, [\from, 349, \to, 415, \dur, 0.12]);
});
sound.("sentry_lost", 0.9, 0.5, { |t|
	play.(t, \reed, [\from, 349, \to, 311, \dur, 0.14]);
	play.(t + 0.2, \reed, [\from, 311, \to, 208, \dur, 0.2, \amp, 0.8]);
	hit.(t + 0.45, [\freq, 110, \thump, 0.3, \boom, 0.04, \low, 1200, \decay, 0.02, \body, 0.3]);
});
sound.("sentry_down", 1.0, 0.6, { |t|
	hit.(t, [\freq, 92, \thump, 0.9, \boom, 0.1, \low, 1400, \decay, 0.05, \grit, 0.15, \bands, [260, 610, 1100, 1900], \ring, 0.07, \body, 0.6]);
	4.do { |i| play.(t + 0.06 + (i * 0.12), \reed, [\from, 440 - (i * 35), \to, 300 - (i * 25), \dur, 0.07]) };
});
sound.("sentry_off", 1.3, 0.55, { |t|
	play.(t, \reed, [\from, 262, \to, 62, \dur, 0.75]);
	hit.(t + 0.8, [\freq, 80, \thump, 0.5, \boom, 0.07, \low, 800, \decay, 0.03, \body, 0.25]);
});
3.do { |i| sound.("sentry_fire_" ++ (i + 1), 0.35, 0.6, { |t| play.(t, \bolt, [\tone, [1, 1.08, 0.93][i]]) }) };
3.do { |i|
	var v = [1, 1.1, 0.92][i];
	sound.("sentry_hit_" ++ (i + 1), 0.4, 0.6, { |t|
		hit.(t, [\freq, 105 * v, \thump, 0.9, \boom, 0.06, \low, 900 * v, \decay, 0.03, \grit, 0.12, \gritFreq, 1700, \gritTime, 0.03, \body, 0.1]);
	});
};

// Falling into the water, a vent running and swallowing something, and a core breaking.
3.do { |i| sound.("splash_" ++ (i + 1), 1.8, 0.75, { |t| play.(t, \splash, [\size, [1.1, 1.25, 1][i]]) }) };
sound.("vent_loop", 8, 0.5, { |t|
	play.(t, \wind, [\dur, 9.4]);
	play.(t, \drone, [\freq, 58, \growl, 0.3, \air, 420, \airAmp, 1, \dur, 9.4]);
}, \xfade, 1, 1);
3.do { |i|
	var v = [1, 1.08, 0.94][i];
	sound.("vent_gulp_" ++ (i + 1), 1.3, 0.75, { |t|
		play.(t, \rush, [\dur, 0.28, \from, 420 * v, \to, 1500 * v, \peak, 0.85, \wide, 0.6, \lowFrom, 60 * v, \lowTo, 150 * v, \sub, 0.5]);
		hit.(t + 0.25, [\freq, 78 * v, \thump, 0.9, \boom, 0.12, \low, 700, \decay, 0.06, \echo, 0.4]);
		play.(t + 0.27, \rush, [\dur, 0.6, \from, 1300 * v, \to, 260 * v, \peak, 0.1, \wide, 0.8, \lowFrom, 130 * v, \lowTo, 50 * v, \sub, 0.5, \room, 0.3]);
	});
};

// A sentry catches fire, with sputtering fuses, and explodes.
sound.("sentry_burn", 3.3, 0.6, { |t|
	play.(t, \rush, [\dur, 0.7, \from, 300, \to, 2200, \peak, 0.25, \wide, 1, \air, 0.9, \lowFrom, 60, \lowTo, 120, \sub, 0.4]);
	play.(t + 0.4, \rush, [\dur, 2.7, \from, 700, \to, 2600, \peak, 0.85, \wide, 1, \air, 0.8, \lowFrom, 55, \lowTo, 130, \sub, 0.35]);
	26.do { |i|
		hit.(t + 0.25 + (i.linexp(0, 25, 1, 3.6) - 1 * 1.1), [\freq, 130 + (i * 7 % 60), \thump, 0.1, \boom, 0.02, \low, 900, \decay, 0.01,
			\grit, 0.3, \gritFreq, 1800 + (i * 311 % 1700), \gritTime, 0.012, \body, 0.05, \echo, 0.1]);
	};
});
3.do { |i|
	sound.("sentry_blast_" ++ (i + 1), 3.2, 0.95, { |t|
		play.(t, \blast, [\size, [0.7, 0.8, 0.62][i], \bright, [1.1, 0.95, 1.2][i], \debris, [1.2, 1, 1.4][i]]);
	});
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
	["PortalLab", "Menu", "Ocean"].do { |name| File.mkdir(outDir +/+ name) };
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
