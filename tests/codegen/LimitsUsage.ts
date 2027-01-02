/* The declared limits in generated TypeScript, used the way a program would write it.
 * The runner checks this file, and does not run it, beside the js/ and the ts/ output of
 * limits.device(). A name that is not declared must not type-check: tsc reports an
 * @ts-expect-error that hides no error, so each of them is a check of its own.
 * Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
 */
import * as api from './device.js';
import * as limits from './device.limits.js';

// Typed as the value, 64-bit integers included.
const low: number = limits.adc.channel1.Gain.range.low;
const step: number = limits.adc.channel1.Gain.step;
const unit: string = limits.adc.channel1.Gain.unit;
const total: bigint = limits.dac.Total.range.high;
const mode: api.types.adc.Mode = limits.adc.channel1.Mode.defaultValue;
const shown: string = (1 / 3).toFixed(limits.adc.channel1.Gain.decimals);
const enabled: boolean = limits.adc.channel1.Enabled.defaultValue;
const taps: api.dac.types.Taps = limits.dac.Taps.defaultValue;
// A member under its struct, a nested struct under members, a call under request and response.
const rate: number = limits.adc.Config.rateHz.range.high;
const window: api.types.adc.Window = limits.adc.Config.window.defaultValue;
const size: string = limits.adc.Config.window.members.size.unit;
const element: number = limits.adc.Windows.members.size.defaultValue;
const delay: string = limits.adc.Measure.request.delayMs.unit;
const reply: string = limits.adc.Measure.response.voltage.unit;
const deeper: number = limits.adc.Measure.response.windows.members.size.range.low;

// A Command that asks: its sentence, which may be empty. The program asks, and sends what was agreed to.
const sentence: string = limits.adc.Measure.ask.text;
const question = limits.status.Clear.ask.text || 'Clear?';

// A form's start value: the declared defaults go into the DTO as they are.
const start: api.types.adc.Config = {
	rateHz: limits.adc.Config.rateHz.defaultValue,
	mode: limits.adc.Config.mode.defaultValue,
	enabled: limits.adc.Config.enabled.defaultValue,
	gains: limits.adc.Config.gains.defaultValue,
	setpoint: 0,
	counter: limits.adc.Config.counter.defaultValue,
	offset: limits.adc.Config.offset.defaultValue,
	window: limits.adc.Config.window.defaultValue,
	spare: 0,
};

// @ts-expect-error the counter's bounds are bigint
const wrong: number = limits.dac.Total.range.high;
// @ts-expect-error a Field that declares nothing is not there
limits.status.Uptime.unit;
// @ts-expect-error a member that declares nothing is not there
limits.adc.Config.spare.unit;
// @ts-expect-error a unit alone brings no range
limits.adc.channel1.Temperature.range.low;
// @ts-expect-error a range alone brings no unit
limits.adc.channel1.Level.unit;
// @ts-expect-error the question is an object, or an empty sentence would read as no question
const notTheSentence: string = limits.adc.Measure.ask;
// @ts-expect-error a Command without a request that does not ask declares nothing
limits.adc.Reset;
// @ts-expect-error decimals are not there where the device says none
limits.adc.channel1.Temperature.decimals;
// @ts-expect-error the constants are read-only
limits.adc.channel1.Gain.unit = 'V';

export const used = [low, step, unit, total, mode, enabled, taps, rate, window, size, element, delay,
	reply, deeper, start, wrong, shown, sentence, question, notTheSentence];
