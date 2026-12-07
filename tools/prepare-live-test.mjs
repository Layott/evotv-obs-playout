// Prepares the portable OBS 33.0.3 for the live test: profile that streams to a local RTMP
// listener, a scene collection with a "Test Live" scene, and the plugin settings (filler,
// capture server address, a fake DPAPI-encrypted secret). Touches only the portable OBS folder.
// Usage: node tools/prepare-live-test.mjs
import { execFileSync } from "node:child_process";
import { mkdirSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { randomBytes } from "node:crypto";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const cfg = join(obs, "config", "obs-studio");
const test = join(root, "_test");
mkdirSync(test, { recursive: true });

// global.ini: no first-run wizard, no updater, our profile and scene collection.
mkdirSync(cfg, { recursive: true });
writeFileSync(
	join(cfg, "global.ini"),
	[
		"[General]",
		"FirstRun=true",
		"EnableAutoUpdates=false",
		"ConfirmOnExit=false",
		"[Basic]",
		"Profile=Test",
		"ProfileDir=Test",
		"SceneCollection=Test",
		"SceneCollectionFile=Test",
		"",
	].join("\r\n"),
);

// OBS 31 and later keep the user choices in user.ini.
writeFileSync(
	join(cfg, "user.ini"),
	["[General]", "FirstRun=true", "ConfirmOnExit=false", "[Basic]", "Profile=Test", "ProfileDir=Test", "SceneCollection=Test", "SceneCollectionFile=Test", "[BasicWindow]", "PreviewProgramMode=false", ""].join("\r\n"),
);

const prof = join(cfg, "basic", "profiles", "Test");
mkdirSync(prof, { recursive: true });
writeFileSync(
	join(prof, "basic.ini"),
	[
		"[General]",
		"Name=Test",
		"[Video]",
		"BaseCX=1280",
		"BaseCY=720",
		"OutputCX=1280",
		"OutputCY=720",
		"FPSType=0",
		"FPSCommon=30",
		"[Output]",
		"Mode=Simple",
		"[SimpleOutput]",
		"VBitrate=3000",
		"ABitrate=128",
		"StreamEncoder=x264",
		"Preset=veryfast",
		"[Audio]",
		"SampleRate=48000",
		"ChannelSetup=Stereo",
		"",
	].join("\r\n"),
);
writeFileSync(
	join(prof, "service.json"),
	JSON.stringify({ type: "rtmp_custom", settings: { server: "rtmp://127.0.0.1:1935/live", key: "test", use_auth: false } }, null, 2),
);

// Scene collection: one scene "Test Live" with a solid colour source.
const sceneDir = join(cfg, "basic", "scenes");
mkdirSync(sceneDir, { recursive: true });
writeFileSync(
	join(sceneDir, "Test.json"),
	JSON.stringify(
		{
			current_scene: "Test Live",
			current_program_scene: "Test Live",
			name: "Test",
			scene_order: [{ name: "Test Live" }],
			sources: [
				{
					id: "color_source_v3",
					versioned_id: "color_source_v3",
					name: "Live colour",
					uuid: "5f1d3c0e-8a52-4a0e-9d2c-3b7a5a1c0001",
					settings: { color: 4278255615, width: 1280, height: 720 },
					enabled: true,
					muted: false,
					volume: 1,
				},
				{
					id: "scene",
					versioned_id: "scene",
					name: "Test Live",
					uuid: "5f1d3c0e-8a52-4a0e-9d2c-3b7a5a1c0002",
					settings: {
						id_counter: 1,
						items: [
							{
								name: "Live colour",
								source_uuid: "5f1d3c0e-8a52-4a0e-9d2c-3b7a5a1c0001",
								id: 1,
								visible: true,
								locked: false,
								align: 5,
								pos: { x: 0, y: 0 },
								scale: { x: 1, y: 1 },
								rot: 0,
								bounds_type: 0,
								bounds_align: 0,
								bounds: { x: 0, y: 0 },
							},
						],
					},
					enabled: true,
					muted: false,
					volume: 1,
				},
			],
			groups: [],
			quick_transitions: [],
			transitions: [],
			transition_duration: 300,
			current_transition: "Cut",
		},
		null,
		2,
	),
);

// Plugin settings with a fake secret encrypted by DPAPI (current user), like the plugin does.
const secret = "test-secret-" + randomBytes(8).toString("hex");
writeFileSync(join(test, "secret.txt"), secret);
const blob = execFileSync(
	"powershell",
	[
		"-NoProfile",
		"-Command",
		"Add-Type -AssemblyName System.Security; [Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($env:EVO_TEST_SECRET),$null,'CurrentUser'))",
	],
	{ encoding: "utf8", env: { ...process.env, EVO_TEST_SECRET: secret } },
).trim();
const plug = join(cfg, "plugin_config", "evotv-playout");
mkdirSync(plug, { recursive: true });
writeFileSync(
	join(plug, "settings.json"),
	JSON.stringify(
		{
			fillerPath: join(test, "clips", "filler-grey.mp4").replaceAll("\\", "/"),
			fillerTitle: "EVO TV",
			apiBase: "http://127.0.0.1:8089",
			streamId: "test-stream",
			secretDpapi: blob,
			report: true,
			automation: true,
		},
		null,
		2,
	),
);
console.log("portable OBS prepared at " + cfg);
