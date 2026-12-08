const fs = require("fs");
const path = require("path");

const sampleRate = 48000;
const channels = 2;
const bitsPerSample = 16;
const bpm = 128;
const beatSeconds = 60 / bpm;
const totalBeats = 64;
const durationSeconds = totalBeats * beatSeconds;
const frameCount = Math.round(durationSeconds * sampleRate);
const left = new Float32Array(frameCount);
const right = new Float32Array(frameCount);

const progression = [
    [48, 52, 55], [43, 47, 50], [45, 48, 52], [41, 45, 48]
];

const melodyBars = [
    [[76, 0, 0.5], [79, 0.5, 0.5], [81, 1, 1], [79, 2, 0.5], [76, 2.5, 0.5], [74, 3, 1]],
    [[74, 0, 0.5], [79, 0.5, 0.5], [83, 1, 1], [81, 2, 0.5], [79, 2.5, 0.5], [74, 3, 1]],
    [[76, 0, 0.5], [81, 0.5, 0.5], [84, 1, 1], [83, 2, 0.5], [81, 2.5, 0.5], [76, 3, 1]],
    [[72, 0, 0.5], [77, 0.5, 0.5], [81, 1, 1], [79, 2, 0.5], [76, 2.5, 0.5], [72, 3, 1]],
    [[76, 0, 0.5], [79, 0.5, 0.5], [84, 1, 0.5], [83, 1.5, 0.5], [81, 2, 1], [79, 3, 1]],
    [[74, 0, 0.5], [79, 0.5, 0.5], [86, 1, 0.5], [83, 1.5, 0.5], [81, 2, 1], [79, 3, 1]],
    [[76, 0, 0.5], [81, 0.5, 0.5], [84, 1, 0.5], [83, 1.5, 0.5], [81, 2, 0.5], [79, 2.5, 0.5], [76, 3, 1]],
    [[72, 0, 0.5], [74, 0.5, 0.5], [76, 1, 0.5], [79, 1.5, 0.5], [76, 2, 0.5], [74, 2.5, 0.5], [72, 3, 1]]
];

function midiFrequency(midi) {
    return 440 * Math.pow(2, (midi - 69) / 12);
}

function panGains(pan) {
    return [Math.sqrt((1 - pan) * 0.5), Math.sqrt((1 + pan) * 0.5)];
}

function addLead(startBeat, lengthBeats, midi, pan) {
    const start = Math.floor(startBeat * beatSeconds * sampleRate);
    const duration = lengthBeats * beatSeconds * 0.9;
    const count = Math.floor(duration * sampleRate);
    const frequency = midiFrequency(midi);
    const [leftGain, rightGain] = panGains(pan);
    let phase = 0;

    for(let i = 0; i < count && start + i < frameCount; i++) {
        const time = i / sampleRate;
        phase += 2 * Math.PI * frequency / sampleRate;
        const attack = Math.min(1, time / 0.012);
        const release = Math.min(1, (duration - time) / 0.09);
        const decay = 0.72 + 0.28 * Math.exp(-3.5 * time);
        const voice = Math.sin(phase) + 0.32 * Math.sin(2 * phase) +
                      0.12 * Math.sin(4 * phase);
        const value = voice * 0.22 * attack * Math.max(0, release) * decay;
        left[start + i] += value * leftGain;
        right[start + i] += value * rightGain;
    }
}

function addPad(startBeat, lengthBeats, midi, pan) {
    const start = Math.floor(startBeat * beatSeconds * sampleRate);
    const duration = lengthBeats * beatSeconds;
    const count = Math.floor(duration * sampleRate);
    const frequency = midiFrequency(midi);
    const [leftGain, rightGain] = panGains(pan);

    for(let i = 0; i < count && start + i < frameCount; i++) {
        const time = i / sampleRate;
        const phase = 2 * Math.PI * frequency * time;
        const attack = Math.min(1, time / 0.08);
        const release = Math.min(1, (duration - time) / 0.16);
        const pulse = 0.8 + 0.2 * Math.sin(2 * Math.PI * 2 * time);
        const value = (Math.sin(phase) + 0.16 * Math.sin(2 * phase)) *
                      0.055 * attack * Math.max(0, release) * pulse;
        left[start + i] += value * leftGain;
        right[start + i] += value * rightGain;
    }
}

function addBass(startBeat, midi) {
    const start = Math.floor(startBeat * beatSeconds * sampleRate);
    const duration = beatSeconds * 0.82;
    const count = Math.floor(duration * sampleRate);
    const frequency = midiFrequency(midi);

    for(let i = 0; i < count && start + i < frameCount; i++) {
        const time = i / sampleRate;
        const phase = 2 * Math.PI * frequency * time;
        const gain = 0.13 * Math.min(1, time / 0.01) * Math.exp(-2.4 * time);
        const value = (Math.sin(phase) + 0.18 * Math.sin(2 * phase)) * gain;
        left[start + i] += value * 0.7;
        right[start + i] += value * 0.7;
    }
}

let randomState = 0x51f15e;
function noise() {
    randomState = (1664525 * randomState + 1013904223) >>> 0;
    return randomState / 0x80000000 - 1;
}

function addKick(startBeat) {
    const start = Math.floor(startBeat * beatSeconds * sampleRate);
    const count = Math.floor(0.18 * sampleRate);
    let phase = 0;
    for(let i = 0; i < count && start + i < frameCount; i++) {
        const time = i / sampleRate;
        const frequency = 120 * Math.exp(-10 * time) + 42;
        phase += 2 * Math.PI * frequency / sampleRate;
        const value = Math.sin(phase) * 0.20 * Math.exp(-18 * time);
        left[start + i] += value;
        right[start + i] += value;
    }
}

function addSnare(startBeat) {
    const start = Math.floor(startBeat * beatSeconds * sampleRate);
    const count = Math.floor(0.16 * sampleRate);
    for(let i = 0; i < count && start + i < frameCount; i++) {
        const time = i / sampleRate;
        const body = Math.sin(2 * Math.PI * 185 * time) * 0.035;
        const value = (noise() * 0.13 + body) * Math.exp(-20 * time);
        left[start + i] += value * 0.8;
        right[start + i] += value;
    }
}

function addHat(startBeat, accent) {
    const start = Math.floor(startBeat * beatSeconds * sampleRate);
    const count = Math.floor(0.055 * sampleRate);
    let previous = 0;
    for(let i = 0; i < count && start + i < frameCount; i++) {
        const time = i / sampleRate;
        const current = noise();
        const highPass = current - previous * 0.88;
        previous = current;
        const value = highPass * (accent ? 0.045 : 0.03) * Math.exp(-55 * time);
        left[start + i] += value;
        right[start + i] += value * 0.82;
    }
}

for(let bar = 0; bar < 16; bar++) {
    const startBeat = bar * 4;
    const chord = progression[bar % progression.length];
    addPad(startBeat, 3.85, chord[0] + 12, -0.48);
    addPad(startBeat, 3.85, chord[1] + 12, 0.04);
    addPad(startBeat, 3.85, chord[2] + 12, 0.48);
    for(let beat = 0; beat < 4; beat++) addBass(startBeat + beat, chord[0] - 12);

    const melody = melodyBars[bar % melodyBars.length];
    for(let i = 0; i < melody.length; i++) {
        const [midi, offset, length] = melody[i];
        const variation = bar >= 8 && bar % 4 === 3 && i === melody.length - 1 ? 12 : 0;
        addLead(startBeat + offset, length, midi + variation, (i % 3 - 1) * 0.08);
    }
}

for(let beat = 0; beat < totalBeats; beat++) {
    addKick(beat);
    if(beat % 4 === 1 || beat % 4 === 3) addSnare(beat);
    addHat(beat, true);
    addHat(beat + 0.5, false);
}

const delay = Math.floor(0.14 * sampleRate);
for(let i = delay; i < frameCount; i++) {
    left[i] += right[i - delay] * 0.10;
    right[i] += left[i - delay] * 0.10;
}

for(let i = 0; i < frameCount; i++) {
    const time = i / sampleRate;
    const fadeIn = Math.min(1, time / 0.04);
    const fadeOut = Math.min(1, (durationSeconds - time) / 0.5);
    const fade = Math.max(0, Math.min(fadeIn, fadeOut));
    left[i] *= fade;
    right[i] *= fade;
}

let peak = 0;
for(let i = 0; i < frameCount; i++) {
    peak = Math.max(peak, Math.abs(left[i]), Math.abs(right[i]));
}
const normalization = peak > 0 ? 0.9 / peak : 1;
const dataSize = frameCount * channels * bitsPerSample / 8;
const wav = Buffer.alloc(44 + dataSize);

wav.write("RIFF", 0, "ascii");
wav.writeUInt32LE(36 + dataSize, 4);
wav.write("WAVE", 8, "ascii");
wav.write("fmt ", 12, "ascii");
wav.writeUInt32LE(16, 16);
wav.writeUInt16LE(1, 20);
wav.writeUInt16LE(channels, 22);
wav.writeUInt32LE(sampleRate, 24);
wav.writeUInt32LE(sampleRate * channels * bitsPerSample / 8, 28);
wav.writeUInt16LE(channels * bitsPerSample / 8, 32);
wav.writeUInt16LE(bitsPerSample, 34);
wav.write("data", 36, "ascii");
wav.writeUInt32LE(dataSize, 40);

for(let i = 0; i < frameCount; i++) {
    const offset = 44 + i * 4;
    wav.writeInt16LE(Math.round(Math.max(-1, Math.min(1, left[i] * normalization)) * 32767), offset);
    wav.writeInt16LE(Math.round(Math.max(-1, Math.min(1, right[i] * normalization)) * 32767), offset + 2);
}

const outputs = process.argv.slice(2);
if(outputs.length === 0) {
    outputs.push(path.join(__dirname, "..", "assets", "Sunny_Steps.wav"));
}

for(const output of outputs) {
    fs.mkdirSync(path.dirname(output), {recursive: true});
    fs.writeFileSync(output, wav);
    process.stdout.write(`Wrote ${output} (${durationSeconds.toFixed(2)} seconds)\n`);
}
