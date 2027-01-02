# Commands

Made from the app's command registry, do not edit by hand: `fortuan_native_ease_test --out DIR --commands docs/commands.md` writes it. The same commands run from the menus, the palette (Cmd/Ctrl+K), keys, macros, My toolbar, OSC and the assistant.

Keys are those of a fresh install; own keys are set in the Workshop. A key works everywhere, or only in the area named behind it.

## File

| Command | Key | Id |
|---|---|---|
| Start screen… | Cmd/Ctrl+N | `file.start` |
| Open… | Cmd/Ctrl+O | `file.open` |
| Settings… | Cmd/Ctrl+, | `app.settings` |
| Quit | Cmd/Ctrl+Q | `app.quit` |
| Time Machine… | Cmd/Ctrl+Shift+H | `project.timeMachine` |
| Keep this version now |  | `project.snapshot` |
| Add a sample folder… |  | `smp.addFolder` |
| Look for new samples |  | `smp.rescan` |
| Account… |  | `settings.account` |
| Community… |  | `community.open` |
| Save As… | Cmd/Ctrl+Shift+S | `file.saveAs` |
| Export… | Cmd/Ctrl+Shift+R | `file.export` |
| Upsample file… |  | `file.improve` |
| Quick export: mixdown |  | `file.quickMix` |
| Quick export: stems |  | `file.quickStems` |
| Export stems… |  | `file.exportStems` |
| Export stems (one file per track)… |  | `file.exportStemsOnly` |
| Export again (next version) | Cmd/Ctrl+Alt+E | `file.exportAgain` |
| Save export choices as a preset… |  | `export.savePreset` |
| New seed for this song's renders |  | `export.seed` |
| Delete picked export preset |  | `export.deletePreset` |
| Place an audio file at playhead… |  | `arr.placeAudio` |
| Bring over projects from the old Fortuan app |  | `file.importElectron` |
| Save project | Cmd/Ctrl+S | `project.save` |
| Open project… |  | `project.open` |
| Save as… |  | `project.saveAs` |
| Export… |  | `project.export` |
| Check sound |  | `project.checkSound` |
| New project… | Cmd/Ctrl+Alt+N | `project.new` |
| Export MIDI (selected clip, or the whole song) | Cmd/Ctrl+Shift+E | `project.exportMidi` |
| Import MIDI file… |  | `file.importMidi` |
| Save my look as a theme file |  | `theme.saveFile` |
| Open a theme file |  | `theme.openFile` |
| Export the selected track as a MIDI file |  | `track.exportMidi` |
| Export stems by group… |  | `export.groupStems` |
| Mastering page (album sequence)… |  | `album.page` |
| Export album… |  | `album.export` |
| Export as DAWproject (for Bitwig, Studio One, Cubase and other apps)… |  | `file.exportDawproject` |
| Save for Live (Ableton Live Set)… |  | `file.exportAbleton` |
| Open a DAWproject (from Bitwig, Studio One, Cubase and other apps)… |  | `file.importDawproject` |
| Open Ableton Live Set… |  | `file.importAbleton` |
| Open Bitwig Studio project… |  | `file.importBitwig` |
| Open REAPER project… |  | `file.importReaper` |
| Open Cubase project… |  | `file.importCubase` |
| Open Logic Pro project… |  | `file.importLogic` |
| Open FL Studio project… |  | `file.importFlStudio` |
| Open Studio One song… |  | `file.importStudioOne` |
| Open Pro Tools session… |  | `file.importProTools` |
| Send bundle and notes per bar |  | `file.bundle` |
| Sign the files I save (on or off) |  | `share.sign` |
| Open SoundFont or SFZ… |  | `file.importSampled` |
| Copies for missing plug-ins… |  | `plugins.copies` |
| Take to Fortuan OS… |  | `plugins.take` |
| Cloud… |  | `cloud.open` |
| Send to cloud now |  | `cloud.sendNow` |
| Keep song out of cloud |  | `cloud.keepOut` |
| Work together… |  | `together.open` |
| Send changes |  | `together.send` |
| Ask for track |  | `together.ask` |
| Give track to anyone |  | `together.give` |
| Take free track |  | `together.take` |
| Clean Up Project… |  | `project.tidy` |
| Save as template… |  | `project.saveTemplate` |
| New song |  | `project.newDefault` |
| Export settings… |  | `settings.export` |
| Performance settings… |  | `settings.performance` |
| Interface and DAC… |  | `settings.audio` |
| Save a copy… |  | `project.saveCopy` |
| Open a backup… |  | `project.openBackup` |
| Choose second backup folder… |  | `project.backupCopyPick` |
| Check file… |  | `project.checkFile` |
| Song info… |  | `project.songInfo` |
| Collect all samples |  | `project.collectSamples` |
| Find missing samples… |  | `project.missingSamples` |
| Duplicate song in a new tab |  | `project.duplicate` |
| Rename song… |  | `project.rename` |
| Close song tab | Cmd/Ctrl+W | `project.close` |
| Next song tab |  | `project.nextTab` |
| Unsaved songs… |  | `project.openAutosave` |

## View

| Command | Key | Id |
|---|---|---|
| Customise Mixer's channels… |  | `mixer.customise` |
| Command palette… | Cmd/Ctrl+K / Cmd/Ctrl+Enter | `app.palette` |
| Next theme |  | `view.themeNext` |
| Choose a theme… |  | `view.themePick` |
| Copy theme code |  | `theme.copyCode` |
| Use theme code on clipboard |  | `theme.pasteCode` |
| Theme from a picture… |  | `theme.fromPicture` |
| Bigger interface | Cmd/Ctrl++ | `view.zoomIn` |
| Smaller interface | Cmd/Ctrl+- | `view.zoomOut` |
| Standard size | Cmd/Ctrl+0 | `view.zoomReset` |
| Close all floating windows |  | `view.closeWindows` |
| Performance test… |  | `view.performance` |
| Frame-rate read-out |  | `view.hud` |
| Workshop: every setting by its id |  | `view.workshop` |
| What is changed |  | `view.whatIsChanged` |
| Customise buttons… |  | `view.controls` |
| Bring all buttons back |  | `view.controlsReset` |
| Settings backups… |  | `settings.backups` |
| Back up every setting now |  | `settings.backupNow` |
| Save my customisations as one file |  | `customise.save` |
| Open a customisations file |  | `customise.open` |
| Reset my customisations… |  | `customise.reset` |
| Bring my customisations back |  | `customise.bringBack` |
| Full screen | F11 | `view.fullScreen` |
| Notifications… |  | `view.notifications` |
| Search settings… |  | `edit.settingsSearch` |
| CPU and frame box |  | `view.cpu` |
| Plug-ins… |  | `plugins.list` |
| Look for new plug-ins |  | `plugins.scan` |
| Push window |  | `view.push` |
| Live setup: your songs, parts and dials for the Push |  | `push.liveSetup` |
| Shapeshift: play a song on Push |  | `push.song` |
| Shapeshift: use this whole song |  | `push.ownSong` |
| Shapeshift: keep my timing in the song |  | `push.ownTiming` |
| Grow: variations of this clip on Push pads |  | `push.grow` |
| Shapeshift window: the Push in 3D |  | `push.window3d` |
| Push: light check |  | `push.lightCheck` |
| Push editor (what the buttons do and how they light) |  | `ctl.pushEditor` |
| Chord Match on the Push pads (Shift + Note) |  | `ctl.chordMatchPush` |
| Sample browser: listen, find similar, fits this song… |  | `smp.panel` |
| Where it clipped… |  | `mix.whereClipped` |
| Customise transport bar |  | `view.moveButtons` |
| Chord Match (chords on top, matching notes below, on the Push pads) |  | `view.chordMemory` |
| Chord Match presets |  | `browser.chords` |
| Hint next chords |  | `chordMatch.hints` |
| Mixer window | Cmd/Ctrl+Alt+M / Shift+M | `view.mixer` |
| Mixer view: Console |  | `mix.view.console` |
| Mixer view: Focus |  | `mix.view.focus` |
| Mixer view: Stage |  | `mix.view.stage` |
| VCA faders |  | `mix.vca` |
| Mix snapshots |  | `mix.snaps` |
| Routing map |  | `mix.routing` |
| Performance impact in Mixer |  | `mixer.impact` |
| Real singer for Vocal (download)… |  | `inst.vocal.singer` |
| Cortex models (download real instruments)… |  | `inst.cortex.models` |
| Follow playhead | Cmd/Ctrl+Shift+F | `view.follow` |
| Song overview | Cmd/Ctrl+Alt+O / Shift+O | `view.overview` |
| Song picture in the Map: hide or show |  | `view.mapOverview` |
| Map: hide or show |  | `view.mapHide` |
| Show the automation of the last knob touched | Shift+A | `auto.lastKnob` |
| Show automation lanes |  | `view.automation` |
| Show / hide devices | Shift+Tab / F12 / Cmd/Ctrl+Alt+4 / D / Shift+D / Shift+Tab (arrangement) | `view.devices` |
| Fold / unfold device |  | `view.foldDevice` |
| Fold / unfold all devices |  | `view.foldDevices` |
| Effects browser (selected track) |  | `view.effectsBrowser` |
| Instrument browser |  | `view.instrumentBrowser` |
| Open the selected clip in the piano roll |  | `view.pianoRoll` |
| Keyboard piano window (show / hide) |  | `view.keyboard` |
| Play notes with the computer keyboard (on / off) | M | `keyboard.play` |
| Chord lane on the timeline (show / hide) |  | `view.chordLane` |
| Chord track and progressions… |  | `chord.track` |
| Settings (open or close) |  | `view.settings` |
| Light mode on / off |  | `view.lightMode` |
| Sections and markers under the ruler (show / hide) |  | `view.sections` |
| Analyser of selected track |  | `view.spectrumOverlay` |
| Extra light on or off |  | `xlt.toggle` |
| Lightest: half resolution on or off |  | `bma.half` |
| MIDI In / Out display on or off |  | `view.midiio` |
| Auto track zoom (selected track opens tall) |  | `view.autozoom` |
| Tempo and time signature lane |  | `view.tempoLane` |
| Show header picture |  | `hdr.picture` |
| Show header volume |  | `hdr.volume` |
| Show header pan |  | `hdr.pan` |
| Show header button row |  | `hdr.buttons` |
| Track controls: arrange the parts of every track |  | `hdr.window` |
| Track controls: back to default layout |  | `hdr.reset` |
| CPU per track and device |  | `view.cpuPer` |
| Reference tracks… |  | `ref.panel` |
| Load a reference song… |  | `ref.add` |
| Remove reference |  | `ref.remove` |
| Map: reference song as a line |  | `ref.line` |
| OSC remote control… |  | `osc.panel` |
| Phone as controller… |  | `phone.panel` |
| Helper computer… |  | `helper.panel` |
| Energy arc on / off (loudness, tracks playing and brightness) |  | `ni.energyArc` |
| Draw your energy line |  | `ni.drawArc` |
| Harmonic ruler on / off (note names along every spectrum view) |  | `ni.harmonicRuler` |
| Check my mix (levels, clashes, mono, high-pass) |  | `ni.mixCheck` |
| Gain staging check (tracks too hot or too quiet, the master's headroom) |  | `ni.gainStaging` |
| Show clashes between tracks |  | `ni.clashes` |
| Mono loss map (what each track loses in mono) |  | `ni.monoLoss` |
| High-pass hints (tracks with low end they do not need) |  | `ni.hpHints` |
| Level journey of the selected track (level after each device) |  | `ni.levelJourney` |
| Frequency map of whole song |  | `ni.freqMap` |
| Kick and bass lab (is the kick in tune with the bass?) |  | `ni.kickBass` |
| Why is this clipping? (where it clipped) |  | `ni.clipExplain` |
| Song Name Ideas |  | `view.songNames` |
| Vocal window |  | `vocal.window` |
| Visualizer |  | `view.visualizer` |
| Visuals on Second Screen |  | `view.visuals` |
| Visuals Preview |  | `view.visualsPreview` |
| Visuals Setup… |  | `visuals.setup` |
| Visuals: Next Video |  | `visuals.next` |
| Visuals: Previous Video |  | `visuals.prev` |
| Visuals: More Intensity |  | `visuals.more` |
| Visuals: Less Intensity |  | `visuals.less` |
| Visuals: Next Colour |  | `visuals.colour` |
| Visuals: Hit Clips |  | `visuals.hits` |
| Master loudness |  | `view.loudness` |
| Analyser | Shift+V | `view.spectrum` |
| Tempo orbit |  | `view.tempoOrbit` |
| Arrangement |  | `view.arrangement` |
| Map on / off |  | `view.map` |
| Next area: tracks, note editor, Mixer, devices, transport | F6 | `view.nextArea` |
| Previous area | Shift+F6 | `view.prevArea` |
| Focus on / off |  | `view.focus` |
| Night on / off |  | `view.night` |
| Browser on / off | Cmd/Ctrl+Alt+B / Cmd/Ctrl+Alt+5 | `view.browser` |
| Samples on / off |  | `view.samples` |
| Stash on / off |  | `view.stash` |
| All presets on / off |  | `view.presets` |
| Your library on / off |  | `view.library` |
| Favourites on / off |  | `view.favourites` |
| Note editor on / off (selected clip) | E / Cmd/Ctrl+Alt+3 / P / E (arrangement) | `view.noteEditor` |
| Automation mode: every track's automation lanes on / off | A | `auto.mode` |
| Taller tracks | Alt++ (arrangement) | `track.taller` |
| Lower tracks | Alt+- (arrangement) | `track.lower` |
| Zoom to selection | Z (arrangement) | `view.zoomSel` |
| Zoom back (the view before Zoom to the selection) | X (arrangement) | `view.zoomBack` |
| Zoom to the selection and back (nothing selected: the whole song) |  | `view.zoomToggle` |
| Zoom to a box: draw it over the tracks (or hold Z and drag) |  | `view.zoomBox` |
| Zoom to loop |  | `view.zoomLoop` |
| The whole song in view: its width and all tracks |  | `view.zoomAll` |
| Fit song's width in view | W (arrangement) | `view.fitWidth` |
| Fit all tracks in view's height | H (arrangement) | `view.fitHeight` |
| Zoom in on time | + (arrangement) | `view.zoomTimeIn` |
| Zoom out on time | - (arrangement) | `view.zoomTimeOut` |
| Search in browser | Cmd/Ctrl+F | `browser.search` |
| Zoom level 1 (far out) |  | `view.zoom1` |
| Zoom level 2 |  | `view.zoom2` |
| Zoom level 3 |  | `view.zoom3` |
| Zoom level 4 |  | `view.zoom4` |
| Zoom level 5 (close) |  | `view.zoom5` |
| Playhead in centre of view |  | `view.playheadCentre` |
| Show start of selection |  | `view.toSelStart` |
| Show end of selection |  | `view.toSelEnd` |
| Scroll back |  | `view.scrollLeft` |
| Scroll on |  | `view.scrollRight` |
| A page back |  | `view.pageLeft` |
| A page on |  | `view.pageRight` |
| Tall tracks and back |  | `view.tracksTall` |
| Low tracks and back |  | `view.tracksSmall` |
| Screen 1 | Alt+1 | `view.screen1` |
| Keep what is shown now as screen 1 | Alt+Shift+1 | `view.screenKeep1` |
| Screen 2 | Alt+2 | `view.screen2` |
| Keep what is shown now as screen 2 | Alt+Shift+2 | `view.screenKeep2` |
| Screen 3 | Alt+3 | `view.screen3` |
| Keep what is shown now as screen 3 | Alt+Shift+3 | `view.screenKeep3` |
| Screen 4 | Alt+4 | `view.screen4` |
| Keep what is shown now as screen 4 | Alt+Shift+4 | `view.screenKeep4` |
| Screen 5 | Alt+5 | `view.screen5` |
| Keep what is shown now as screen 5 | Alt+Shift+5 | `view.screenKeep5` |
| Screen 6 | Alt+6 | `view.screen6` |
| Keep what is shown now as screen 6 | Alt+Shift+6 | `view.screenKeep6` |
| Screen 7 | Alt+7 | `view.screen7` |
| Keep what is shown now as screen 7 | Alt+Shift+7 | `view.screenKeep7` |
| Screen 8 | Alt+8 | `view.screen8` |
| Keep what is shown now as screen 8 | Alt+Shift+8 | `view.screenKeep8` |
| Screen 9 | Alt+9 | `view.screen9` |
| Keep what is shown now as screen 9 | Alt+Shift+9 | `view.screenKeep9` |
| Screens: keep, name or remove |  | `view.screens` |
| Workshop: commands, macros and my toolbar |  | `view.commandsTab` |

## Help

| Command | Key | Id |
|---|---|---|
| About Fortuan |  | `app.about` |
| Reset every setting… |  | `help.resetAll` |
| Check for updates… |  | `help.checkUpdates` |
| Revert to older version… |  | `help.revert` |
| Run benchmark (B1: Light, Normal, Heavy)… |  | `help.benchmark` |
| Restart Fortuan |  | `app.restart` |
| Restart in safe mode… |  | `help.safeMode` |
| Show settings folder |  | `help.showFolder` |
| Keyboard shortcuts | Cmd/Ctrl+/ | `help.shortcuts` |
| What is new |  | `help.whatsNew` |
| Controllers and MIDI mappings |  | `ctl.mappings` |
| Learn Push, step by step |  | `push.learn` |
| Run benchmark with an Instruments trace… |  | `help.benchmarkTrace` |
| Run benchmark, Light only… |  | `help.benchmarkLight` |
| Stop benchmark |  | `help.benchmarkStop` |
| Connect Claude… |  | `help.connectClaude` |
| Engineers |  | `help.assistant` |
| Command palette (every command, and Assistant) |  | `help.palette` |
| Key sheet (every shortcut at a glance) | Shift+/ | `help.keySheet` |
| Why no sound? |  | `help.noSound` |
| Words I've Met |  | `help.words` |
| Warm-Up |  | `help.warmUp` |
| Tutorials… |  | `help.lessons` |
| Look around |  | `help.tour` |
| Help menu |  | `help.menu` |
| Tutorial: Your first sound |  | `lm.firstSound` |
| Tutorial: Faster and slower |  | `lm.tempo` |
| Tutorial: A bass line |  | `lm.bassLine` |
| Tutorial: Your own sound |  | `lm.ownSound` |
| Tutorial: Look around |  | `lm.lookAround` |
| Tutorial: Your first beat |  | `lm.firstBeat` |
| Tutorial: Loops and their keys |  | `lm.loops` |
| Tutorial: Record your voice or a guitar |  | `lm.recordVoice` |
| Tutorial: Save and export a song |  | `lm.saveExport` |
| Tutorial: Chords that fit |  | `lm.chords` |
| Tutorial: A melody over chords |  | `lm.melody` |
| Tutorial: Synth basics |  | `lm.synthBasics` |
| Tutorial: Effects: delay, reverb, EQ |  | `lm.effects` |
| Tutorial: From loop to song |  | `lm.loopToSong` |
| Tutorial: Levels, pan, sends and groups |  | `lm.levels` |
| Tutorial: A rolling bass |  | `lm.rollingBass` |
| Tutorial: Sidechain kick and bass |  | `lm.sidechain` |
| Tutorial: A build with a filter sweep |  | `lm.filterBuild` |
| Tutorial: Mixing a drop |  | `lm.mixDrop` |
| Tutorial: Music to a film |  | `lm.musicToFilm` |
| Tutorial: Speech, takes and export |  | `lm.finishFilm` |
| Set up again… |  | `help.setup` |
| Send feedback… |  | `help.feedback` |
| Report a problem… |  | `help.report` |
| Report an assistant answer… |  | `assistant.report` |
| What Fortuan learned… |  | `help.learned` |
| Tips… |  | `help.tips` |
| Point at things | F1 | `help.tutorial` |
| Terminal |  | `app.terminal` |

## Edit

| Command | Key | Id |
|---|---|---|
| Undo history… |  | `edit.undoHistory` |
| MIDI learn | Cmd/Ctrl+M | `ctl.learn` |
| Double clip |  | `clip.double` |
| Stop all controllers (MIDI control off) |  | `ctl.stopAll` |
| Clear clip log |  | `mix.clearClips` |
| Undo | Cmd/Ctrl+Z | `edit.undo` |
| Redo | Cmd/Ctrl+Shift+Z | `edit.redo` |
| Headroom guard: on or off |  | `mix.guardToggle` |
| Headroom guard: reset to 0 dB |  | `mix.guardReset` |
| Generate notes (Euclid, melody, transforms)… |  | `note.generate` |
| Sing to notes… |  | `note.sing` |
| Split into stems… |  | `audio.splitStems` |
| AI voices: sing with another voice… |  | `audio.voiceAi` |
| Snap on or off | Cmd/Ctrl+4 | `snap.toggle` |
| Snap: next step |  | `snap.next` |
| Snap and grid menu |  | `snap.menu` |
| Mouse tools: left and right button | T (arrangement) | `tools.menu` |
| Copy | Cmd/Ctrl+C (arrangement) | `edit.copy` |
| Cut | Cmd/Ctrl+X (arrangement) | `edit.cut` |
| Paste | Cmd/Ctrl+V (arrangement) | `edit.paste` |
| Delete selection | Delete (arrangement) | `edit.delete` |
| Redo (second key) | Cmd/Ctrl+Y | `edit.redoAlt` |
| Duplicate clip | Cmd/Ctrl+D (arrangement) | `clip.duplicate` |
| Split clip at the playhead (with a time range: at its edges) | Cmd/Ctrl+E / Shift+S | `clip.split` |
| Join the selected clips and fill the gaps | Cmd/Ctrl+J (arrangement) | `clip.glue` |
| Stash selected clips |  | `clip.stash` |
| Mute / unmute selected clip |  | `clip.mute` |
| Rename selected clip |  | `clip.rename` |
| Note on selected clip |  | `clip.note` |
| Crossfade selected clips |  | `clip.xfade` |
| Move selected clips later by a step (the step follows the zoom) |  | `clip.nudge` |
| Move clips later by a bigger step (4 times) |  | `clip.nudgeBig` |
| Move clips later by the finest step (1/64 note) |  | `clip.nudgeFine` |
| Move selected clips to track below |  | `clip.moveToTrack` |
| Insert silence (as long as the range, or asks how much) | Cmd/Ctrl+I / Cmd/Ctrl+Shift+P (arrangement) | `time.insert` |
| Delete time (range, closing gap) | Cmd/Ctrl+Shift+Delete / Shift+Backspace (arrangement) | `time.delete` |
| Duplicate time (range, on every track) | Cmd/Ctrl+Shift+D (arrangement) | `time.duplicate` |
| Insert an empty bar at playhead |  | `arr.insertBars` |
| Delete the section at the playhead and close the gap |  | `arr.secDelete` |
| Duplicate section at playhead |  | `arr.secDup` |
| Mute selected track |  | `track.mute` |
| Solo selected track | S | `track.solo` |
| Solo the selected track: add it, or only it |  | `track.soloOther` |
| Solo only selected tracks, and back |  | `track.soloOnly` |
| Clear every solo |  | `track.clearSolos` |
| Group selected tracks | Cmd/Ctrl+G | `track.group` |
| Ungroup | Cmd/Ctrl+Shift+G | `track.ungroup` |
| Edit group's tracks together, or one by one |  | `track.editTogether` |
| Colour tracks with theme's colours |  | `track.lookColors` |
| Simplify automation (fewer dots) on the selected track |  | `auto.simplify` |
| Split stereo pan on or off |  | `track.splitPan` |
| Quantize selected clip (1/16) | Cmd/Ctrl+U / Q (arrangement) | `clip.quantize16` |
| Make step sequencer clip |  | `clip.toSteps` |
| Make normal MIDI clip |  | `clip.toNotes` |
| Edit steps of selected clip |  | `clip.editSteps` |
| Slice selected audio clip… |  | `smp.slice` |
| Add a section at playhead… |  | `arr.secAdd` |
| Rename section at playhead… |  | `arr.secRename` |
| The section at the playhead gets its own mix, as it is now |  | `arr.secMix` |
| Mix of the song again in the section at the playhead |  | `arr.secMixOff` |
| Rename selected section… | Enter (arrangement) | `arr.secRenameSel` |
| Add a marker at playhead |  | `arr.marker` |
| Insert several bars at playhead… |  | `arr.insertSeveral` |
| Insert silence… |  | `time.silence` |
| Rename selected track |  | `track.rename` |
| Colour of selected track… |  | `track.colour` |
| Marquee tool (time range) | 2 (arrangement) | `tool.range` |
| More mouse tools… |  | `tool.more` |
| Tool Picker… |  | `picker.page` |
| Edit Tool Picker |  | `picker.edit` |
| Macro devices… |  | `deck.page` |
| New empty version of track |  | `track.versionNew` |
| New version of the track as a copy |  | `track.versionCopy` |
| Next version of track |  | `track.versionNext` |
| Previous version of track |  | `track.versionPrev` |
| Rename this version of track… |  | `track.versionRename` |
| Delete this version of track |  | `track.versionDelete` |
| Mute or unmute inside range |  | `range.mute` |
| Split clips at range's edges |  | `range.split` |
| Another range after this one |  | `range.addNext` |
| Stretch range to half its length |  | `range.stretchHalf` |
| Stretch range to twice its length |  | `range.stretchTwice` |
| Transform the marquee or the selected clips: handles on / off |  | `range.transform` |
| Marquee: copy it and change it again | Alt+D (arrangement) | `range.again` |
| Marquee backwards |  | `range.backwards` |
| Marquee upside down |  | `range.upsideDown` |
| Stretch range… |  | `range.stretch` |
| Next take (lane below) | Cmd/Ctrl+↓ (arrangement) | `take.next` |
| Previous take (lane above) | Cmd/Ctrl+↑ (arrangement) | `take.prev` |
| Duplicate selected track |  | `track.duplicate` |
| Freeze or unfreeze selected track | Cmd/Ctrl+Alt+Shift+F | `track.freeze` |
| Freeze selected track and keep dials… |  | `track.keepDials` |
| Bounce the selected track to a new audio track |  | `track.bounce` |
| Note on selected track |  | `track.note` |
| Pad and key pressure on or off |  | `midi.pressure` |
| MPE input on or off |  | `midi.mpe` |
| Loop recording of notes: take lanes or one take |  | `rec.midiTakes` |
| Reduced latency on or off |  | `mx.dualPath` |
| Add a tempo change at playhead |  | `arrange.addTempo` |
| High quality everywhere in this song |  | `sq.cleanAll` |
| High quality off everywhere in this song |  | `sq.classicAll` |
| Inner rate 4× in this song: on or off |  | `sq.innerRate` |
| Extract groove from selected clip |  | `groove.extract` |
| Groove window |  | `groove.window` |
| Groove on or off (selected clips) |  | `groove.onOff` |
| Take groove off selected clips |  | `groove.remove` |
| Duplicate as linked copy |  | `clip.linkedDup` |
| Make unique (break link) |  | `clip.unique` |
| Tie selected clips together (again: untie) | Shift+G (arrangement) | `clip.tie` |
| Lock selected clips (again: unlock) |  | `clip.lock` |
| Rotate what is in the clip later by a step |  | `clip.rotateLater` |
| Rotate what is in the clip earlier by a step |  | `clip.rotateEarlier` |
| Lock automation to the song (moving a clip leaves it in place) |  | `auto.stay` |
| Duplicate clips: start dragging with Shift held |  | `clip.dragCopy` |
| Select clips with a rectangle |  | `clip.marquee` |
| Note chance, ratchet and condition… |  | `note.chance` |
| Note slide and pressure… |  | `note.expr` |
| Draw automation over the range (fade, swell, dip, hold) |  | `auto.range` |
| Repeat, stretch, cut or copy the automation piece of the range |  | `auto.piece` |
| Scale, tilt or stretch the automation curve in the range |  | `auto.curve` |
| Put a box around the selected automation dots |  | `auto.box` |
| Random range of selected automation dots |  | `auto.random` |
| Make tempo follow this clip… |  | `clip.tempoFollow` |
| Line up with lead… |  | `clip.lineUp` |
| Double vocal… |  | `clip.vocalDouble` |
| Warp tool: widen an audio clip in place and drag its hits | Shift+W (arrangement) | `wz.tool` |
| Fair compare: the selected track's last effect off and on |  | `fx.fair` |
| Blind test: selected track's last effect |  | `fx.blind` |
| Delta: hear only what the last effect changes, or the song again |  | `fx.difference` |
| End fair compare: switch the compared device back on |  | `fx.fairOff` |
| Limiter: learn loudness from whole song |  | `limiter.learn` |
| Pitch tool: retune the notes of an audio clip right on the clip |  | `cpt.tool` |
| Bounce | Cmd/Ctrl+B (arrangement) | `edit.bounce` |
| Bounce options… |  | `clip.bounce` |
| Turn clip around |  | `clip.turn` |
| Paste as audio | Cmd/Ctrl+Alt+V (arrangement) | `edit.pasteAudio` |
| Move whole song to another key… |  | `song.key` |
| Tuning: Equal 12 |  | `tuning.equal12` |
| Tuning: Rast (Arabic) |  | `tuning.rastarabic` |
| Tuning: Suznak |  | `tuning.suznak` |
| Tuning: Nairuz |  | `tuning.nairuz` |
| Tuning: Bayati (Arabic) |  | `tuning.bayatiarabic` |
| Tuning: Husayni |  | `tuning.husayni` |
| Tuning: Hijaz (Arabic) |  | `tuning.hijazarabic` |
| Tuning: Sikah |  | `tuning.sikah` |
| Tuning: Huzam |  | `tuning.huzam` |
| Tuning: Iraq |  | `tuning.iraq` |
| Tuning: Hicaz (Turkish) |  | `tuning.hicazturkish` |
| Tuning: Rast (Turkish) |  | `tuning.rastturkish` |
| Tuning: Uşşak (Turkish) |  | `tuning.uakturkish` |
| Tuning: Shur (Persian) |  | `tuning.shurpersian` |
| Tuning: Chahargah (Persian) |  | `tuning.chahargahpersian` |
| Tuning: Pure swaras (India) |  | `tuning.pureswarasindia` |
| Tuning: 22 shruti (India) |  | `tuning.22shrutiindia` |
| Tuning: Twelve lü (China) |  | `tuning.twelvelchina` |
| Tuning: Slendro (gamelan) |  | `tuning.slendrogamelan` |
| Tuning: Pelog (gamelan) |  | `tuning.peloggamelan` |
| Tuning: Thai 7 |  | `tuning.thai7` |
| Tuning: Pure major |  | `tuning.puremajor` |
| Tuning: Blue notes |  | `tuning.bluenotes` |
| Tuning: Pythagorean |  | `tuning.pythagorean` |
| Tuning: Quarter-comma meantone |  | `tuning.quartercommameantone` |
| Tuning: Werckmeister III |  | `tuning.werckmeisteriii` |
| Tuning: Equal 19 |  | `tuning.equal19` |
| Tuning: Equal 24 |  | `tuning.equal24` |
| Tuning: Equal 31 |  | `tuning.equal31` |
| Tuning: Equal 53 |  | `tuning.equal53` |
| Tuning: Bohlen-Pierce |  | `tuning.bohlenpierce` |
| Tuning: Unease |  | `tuning.unease` |
| Tuning: Alien |  | `tuning.alien` |
| Tuning: Deep space |  | `tuning.deepspace` |
| Tuning: Old piano |  | `tuning.oldpiano` |
| Tuning: Stretched |  | `tuning.stretched` |
| Tuning: Sunken |  | `tuning.sunken` |
| Concert pitch: 440 Hz |  | `pitch.440hz` |
| Concert pitch: 432 Hz |  | `pitch.432hz` |
| Concert pitch: C = 256 Hz |  | `pitch.c256hz` |
| Concert pitch: C = 528 Hz |  | `pitch.c528hz` |
| Concert pitch: Om 136.1 Hz |  | `pitch.om1361hz` |
| Concert pitch: Earth day 194.2 Hz |  | `pitch.earthday1942hz` |
| Concert pitch: Earth resonance 7.83 Hz |  | `pitch.earthresonance783hz` |
| Concert pitch: Moon 210.4 Hz |  | `pitch.moon2104hz` |
| Concert pitch: 415 Hz |  | `pitch.415hz` |
| Concert pitch: 430 Hz |  | `pitch.430hz` |
| Concert pitch: 442 Hz |  | `pitch.442hz` |
| Tuning… |  | `song.tuning` |
| Split the selected clips into tracks, by voice or by drum… |  | `clip.splitVoices` |
| Start me a loop |  | `project.startLoop` |
| Select all clips | Cmd/Ctrl+A (arrangement) | `edit.selectAll` |
| Scissors tool on / off | 5 (arrangement) | `tool.scissors` |
| Back to automation (every lane that is off plays again) |  | `auto.back` |
| New return track | Cmd/Ctrl+Alt+T | `track.newReturn` |
| Select track above | ↑ (arrangement) | `track.selPrev` |
| Select track below | ↓ (arrangement) | `track.selNext` |
| Fold or unfold the selected track (a group: its tracks, a track: its automation lanes) | U (arrangement) | `track.fold` |
| Fold or unfold every group | Alt+U (arrangement) | `track.foldAll` |
| Rename (the selected clip, else the selected track) | Cmd/Ctrl+R | `edit.rename` |
| Deactivate (mute) the selection: the range, the clips, else the track | 0 (arrangement) | `edit.deactivate` |
| Chop into 2 equal pieces (the clips, or the notes selected in the note editor) |  | `clip.chop2` |
| Chop into 3 equal pieces (the clips, or the notes selected in the note editor) |  | `clip.chop3` |
| Chop into 4 equal pieces (the clips, or the notes selected in the note editor) |  | `clip.chop4` |
| Chop into 6 equal pieces (the clips, or the notes selected in the note editor) |  | `clip.chop6` |
| Chop into 8 equal pieces (the clips, or the notes selected in the note editor) |  | `clip.chop8` |
| Chop into 16 equal pieces (the clips, or the notes selected in the note editor) |  | `clip.chop16` |
| Crop clips to time range | Cmd/Ctrl+Shift+J (arrangement) | `clip.crop` |
| Create fade or crossfade (the range, or the selected audio clips) | Cmd/Ctrl+Alt+F (arrangement) | `clip.fade` |
| Delete the fades (the range, or the selected audio clips) | Cmd/Ctrl+Alt+Backspace (arrangement) | `clip.fadesOff` |
| Reverse selected audio clips | R (arrangement) | `clip.reverse` |
| Insert an empty MIDI clip (the range, or one bar at playhead) | Cmd/Ctrl+Shift+M (arrangement) | `clip.newMidi` |
| Move the selected clips to the track above | Alt+↑ (arrangement) | `clip.trackUp` |
| Move the selected clips to the track below | Alt+↓ (arrangement) | `clip.trackDown` |
| Cut time (the range on every track, closing the gap) | Cmd/Ctrl+Shift+X (arrangement) | `time.cut` |
| Copy time (range on every track) |  | `time.copy` |
| Paste time (at the playhead, moving the rest later) | Cmd/Ctrl+Shift+V (arrangement) | `time.paste` |
| Pointer tool | 1 (arrangement) | `tool.pointer` |
| Draw (pencil) tool on / off | B / 3 (arrangement) | `tool.pencil` |
| Eraser tool on / off | 4 (arrangement) | `tool.eraser` |
| Lasso tool on / off: a loose shape around notes or automation dots |  | `tool.lasso` |
| Listen tool on / off (hold Y: press a clip to hear only it, drag the ruler to scrub) | Y (arrangement) | `tool.listen` |
| Fade tool on / off | F (arrangement) | `tool.fade` |
| Narrower grid | Cmd/Ctrl+1 / , | `grid.narrow` |
| Wider grid | Cmd/Ctrl+2 / . | `grid.widen` |
| Triplet grid on / off | Cmd/Ctrl+3 | `grid.triplet` |
| Smart snap (follows the zoom and what is there) on / off | Cmd/Ctrl+5 / / | `grid.adaptive` |
| Undo, and again: redo |  | `edit.undoToggle` |
| Select nothing |  | `edit.selectNone` |
| Invert selection of clips |  | `edit.invertSel` |
| Paste at the same place it was copied from |  | `edit.pasteOrigin` |
| Select previous clip on track |  | `clip.selPrev` |
| Select next clip on track |  | `clip.selNext` |
| Add previous clip to selection |  | `clip.selPrevAdd` |
| Add next clip to selection |  | `clip.selNextAdd` |
| Select all clips that follow |  | `clip.selFollowing` |
| Select clips inside loop |  | `clip.selLoop` |
| Select muted clips |  | `clip.selMuted` |
| Select every clip on track |  | `clip.selTrack` |
| Time range starts at playhead |  | `range.markIn` |
| Time range ends at playhead |  | `range.markOut` |
| Select back to the start of the song |  | `range.toStart` |
| Select on to the end of the song |  | `range.toEnd` |
| Select back a grid step |  | `range.stepBack` |
| Select on a grid step |  | `range.stepForward` |
| Move the time range back a grid step (its content stays) |  | `range.left` |
| Move the time range on a grid step (its content stays) |  | `range.right` |
| The time range before this one, as long |  | `range.prevLen` |
| The time range after this one, as long |  | `range.nextLen` |
| A time range around selected clips |  | `range.fromClips` |
| Move the selected clips back a grid step |  | `clip.left` |
| Move the selected clips on a grid step |  | `clip.right` |
| Move selected clips back a beat |  | `clip.leftBeat` |
| Move selected clips on a beat |  | `clip.rightBeat` |
| Move selected clips back a bar |  | `clip.leftBig` |
| Move selected clips on a bar |  | `clip.rightBig` |
| Move the selected clips back by 1/64 note |  | `clip.leftFine` |
| Move the selected clips on by 1/64 note |  | `clip.rightFine` |
| Move selected clips to playhead |  | `clip.toPlayhead` |
| Move the selected clips so that they end at the playhead |  | `clip.endToPlayhead` |
| The clip starts at the playhead (what is before is cut off) |  | `clip.trimStart` |
| The clip ends at the playhead (what is after is cut off) |  | `clip.trimEnd` |
| Fade in up to playhead |  | `clip.fadeInHere` |
| Fade out from playhead |  | `clip.fadeOutHere` |
| Clip starts a grid step earlier |  | `clip.startLeft` |
| Clip starts a grid step later |  | `clip.startRight` |
| Clip ends a grid step earlier |  | `clip.shorter` |
| Clip ends a grid step later |  | `clip.longer` |
| Mute selected clips |  | `clip.muteOn` |
| Unmute selected clips |  | `clip.muteOff` |
| Clip gain 1 dB louder |  | `clip.gainUp` |
| Clip gain 1 dB softer |  | `clip.gainDown` |
| Transpose selected clips up a semitone |  | `clip.semiUp` |
| Transpose selected clips down a semitone |  | `clip.semiDown` |
| Transpose selected clips up an octave |  | `clip.octUp` |
| Transpose selected clips down an octave |  | `clip.octDown` |
| Loop the clip: repeat it up to the next clip, or take the repeats away |  | `clip.loop` |
| Split clips at the edges of the range, or of the loop |  | `clip.splitLoop` |
| Split the audio clips at their hits (transients) |  | `clip.splitHits` |
| Delete selected track |  | `track.delete` |
| New track with the same instrument and effects, without clips |  | `track.newLike` |
| Input monitoring of the selected track: off, auto, in |  | `track.monitor` |
| Add track above to selection |  | `track.selPrevAdd` |
| Add track below to selection |  | `track.selNextAdd` |
| Select first track |  | `track.first` |
| Select last track |  | `track.last` |
| Track 1 on / off |  | `track.mute1` |
| Track 2 on / off |  | `track.mute2` |
| Track 3 on / off |  | `track.mute3` |
| Track 4 on / off |  | `track.mute4` |
| Track 5 on / off |  | `track.mute5` |
| Track 6 on / off |  | `track.mute6` |
| Track 7 on / off |  | `track.mute7` |
| Track 8 on / off |  | `track.mute8` |
| Unmute every track |  | `track.clearMutes` |
| Selected track 1 dB louder |  | `track.louder` |
| Selected track 1 dB softer |  | `track.softer` |
| Record automation on / off |  | `auto.write` |
| Shuffle: clips close up without gaps (ripple) |  | `mode.shuffle` |
| Clips that overlap crossfade by themselves |  | `mode.xfade` |
| Slip: clips move freely, off grid |  | `mode.slip` |
| Grid: clips move on grid |  | `mode.grid` |
| Next edit mode: Shuffle, Slip, Grid |  | `mode.next` |
| Glue tool on / off |  | `tool.glue` |
| Mute tool on / off |  | `tool.mute` |
| Next tool |  | `tool.next` |
| Previous tool |  | `tool.prev` |
| Tool menu: press a letter to pick the tool |  | `tools.letters` |
| Do that again: the last edit on what is selected now | Alt+R | `edit.again` |

## Developer

| Command | Key | Id |
|---|---|---|
| Scaling Lab… |  | `view.scaleLab` |
| Sound Lab: Fortuan's own presets |  | `view.soundPicker` |
| Picks… |  | `dev.picks` |
| Artist Name Lab |  | `view.nameLab` |
| Sound Lab… |  | `dev.soundLab` |
| Desktop SDK… |  | `dev.sdk` |
| Rebuild Song from Audio… |  | `song.rebuild` |
| Swap Drum Kit and Drum Audio |  | `song.rebuildSwap` |

## Insert

| Command | Key | Id |
|---|---|---|
| Add a plug-in… |  | `plugins.add` |
| Add a Cortex track (physical instrument) |  | `inst.cortex.add` |
| Add Synapse to selected track |  | `fx.snps.add` |
| New audio track | Cmd/Ctrl+T / Cmd/Ctrl+Shift+A | `track.newAudio` |
| New instrument track | Cmd/Ctrl+Shift+T / Cmd/Ctrl+Shift+I | `track.newInstrument` |
| New step sequencer clip |  | `clip.newSteps` |
| Add a Filament track (physical instrument) |  | `inst.fila.add` |
| Add a Lattice track (physical instrument) |  | `inst.latt.add` |
| Add a Monolith track (physical instrument) |  | `inst.mlth.add` |
| Add a Quasar track (the black hole instrument) |  | `inst.quasar.add` |
| Add a Resonant Matter track (the physical instrument) |  | `inst.rmat.add` |
| Add a Topograph track (physical instrument) |  | `inst.topo.add` |
| Add a Proxima Centauri track (the alien spaceship synth) |  | `inst.acen.add` |
| Add a Starlings track (a flock of tones) |  | `inst.starl.add` |
| Add a Butterfly track (a synth that runs on chaos) |  | `inst.bfly.add` |
| Add a Rosetta track (two sounds in one note that melt into each other) |  | `inst.meldo.add` |
| Add an Electrum track (melts any two instruments into one) |  | `inst.etrum.add` |
| Add a Keys track (organ, electric piano, clav and tape strings) |  | `inst.keybd.add` |
| Add a Cicadas track (a swarm that sings along with the song) |  | `inst.cicad.add` |
| Add a Gaia track (the Earth as an instrument) |  | `inst.gaia.add` |
| Add a Carousel track (a turning drum that plucks and bows a ring of strings, bells or wood) |  | `inst.carou.add` |
| Add a Vocal track (a voice built from a real throat) |  | `inst.thrt.add` |
| Add a Canvas track (paint sound) |  | `inst.canvs.add` |
| Add Talk Box to selected track |  | `fx.thrt.add` |
| Add Gaia to selected track (the Earth as an effect) |  | `fx.gaia.add` |
| Add Black Hole to selected track |  | `fx.blackHole.add` |
| Add Filament to selected track |  | `fx.fila.add` |
| Add Lattice to selected track |  | `fx.latt.add` |
| Add Grid FX to selected track |  | `fx.grfx.add` |
| Add Grid Notes to selected track |  | `fx.grnt.add` |
| Add Prism to selected track |  | `fx.prism.add` |
| Add Tide to selected track |  | `fx.tide.add` |
| Add Abacus to selected track |  | `fx.abac.add` |
| Add Catch to selected track |  | `fx.catch.add` |
| Add Colibri to selected track |  | `fx.colib.add` |
| Add Bad Signal to selected track |  | `fx.bsig.add` |
| Add an Outboard track (plays a hardware synth over MIDI) |  | `inst.outbi.add` |
| Add Outboard to selected track |  | `fx.outbd.add` |
| Add Looper to selected track |  | `fx.loopr.add` |
| Add Punch Card to selected track |  | `fx.pcard.add` |
| Add Move to selected track |  | `fx.move.add` |
| Add Distort to selected track |  | `fx.heat.add` |
| Add Widen to selected track |  | `fx.widen.add` |
| Add Tape & Vinyl to selected track |  | `fx.wear.add` |
| Add Detail to selected track |  | `fx.detail.add` |
| Add Chop to selected track |  | `fx.chop.add` |
| Add Ceiba to selected track |  | `fx.ceiba.add` |
| Add Crystal Forest to selected track |  | `fx.obsid.add` |
| Add Serpent to selected track |  | `fx.serp.add` |
| Proxima Centauri: play the test note for a second |  | `inst.acen.preview` |
| Device Builder… |  | `device.workshop` |
| Add a device from a file |  | `device.import` |

## Devices

| Command | Key | Id |
|---|---|---|
| Swap for Next Similar Sound |  | `similar.next` |
| Swap Back to Previous Similar Sound |  | `similar.prev` |
| Back to First Sound |  | `similar.first` |
| Keep This as First Sound |  | `similar.keep` |
| Drum Kit: Swap the Selected Pad for a Similar Sound |  | `similar.pad.next` |
| Drum Kit: Selected Pad One Similar Sound Back |  | `similar.pad.prev` |
| Drum Kit: Selected Pad Back to Its First Sound |  | `similar.pad.first` |
| Drum Kit: Lock the Selected Pad for Similar Swaps |  | `similar.pad.lock` |
| Proxima Centauri: store the knobs as state B |  | `inst.acen.setB` |
| Proxima Centauri: jump between A and B |  | `inst.acen.ab` |
| Quasar: store knobs as state B |  | `inst.quasar.setB` |
| Quasar: jump between A and B |  | `inst.quasar.ab` |
| Black Hole: store the knobs as state B |  | `fx.blackHole.setB` |
| Black Hole: jump between A and B |  | `fx.blackHole.ab` |
| Proxima Centauri: start or stop the Abduction pull |  | `inst.acen.abduct` |
| Proxima Centauri: load a sample as the isotope |  | `inst.acen.loadSample` |
| Filament: render middle C to a new audio track |  | `inst.fila.render` |
| Resonant Matter: render middle C to a new audio track |  | `inst.rmat.render` |
| Lattice: render middle C to a new audio track |  | `inst.latt.render` |
| Monolith: render middle C to a new audio track |  | `inst.mlth.render` |
| Topograph: render middle C to a new audio track |  | `inst.topo.render` |
| Proxima Centauri: render the test note to a new audio track |  | `inst.acen.render` |
| Cortex: render middle C to a new audio track |  | `inst.cortex.render` |
| Sampler zones and round robin… |  | `smp.zones` |
| Put the selected track’s effects in a rack |  | `fx.rack` |
| Add a saved rack |  | `fx.rackPreset` |
| Rack: chains, devices and macros… |  | `fx.rackPanel` |

## Transport

| Command | Key | Id |
|---|---|---|
| Record | F9 / Shift+R | `transport.record` |
| Arm selected track for recording | C | `rec.arm` |
| Arm the selected track: add it, or only it |  | `rec.armOther` |
| Stop recording and throw take away |  | `rec.discard` |
| Keep what was just played or sung (armed audio tracks) |  | `rec.keepPlayed` |
| Disarm all tracks |  | `rec.disarmAll` |
| Punch in and out: record only between the locators |  | `rec.punch` |
| Fixed length recording on or off |  | `rec.fixed` |
| Record settings |  | `rec.menu` |
| Quantize notes while recording on or off |  | `rec.quantize` |
| Capture what you just played | Cmd/Ctrl+Shift+C | `transport.capture` |
| Open capture panel |  | `capture.window` |
| Capture history |  | `capture.history` |
| Capture settings |  | `capture.menu` |
| Forget notes played so far |  | `capture.forget` |
| Go to start | Home | `transport.home` |
| Stop |  | `transport.stop` |
| Stand Still |  | `transport.still` |
| Cycle (loop) on / off | L | `transport.loop` |
| Next best loop | Alt+Shift+L | `loop.smartNext` |
| Metronome | O | `transport.metronome` |
| Count-in on / off |  | `transport.countIn` |
| Tap tempo |  | `transport.tapTempo` |
| Metronome settings |  | `transport.metronomeMenu` |
| Loop selected clips |  | `loop.sel` |
| Loop selected range or clips |  | `time.loop` |
| Clip launcher: back to arrangement | F10 | `ses.back` |
| Clip launcher: stop all clips |  | `ses.stopAll` |
| Loop section at playhead |  | `arr.secLoop` |
| Go to next section | Alt+. | `arr.secNext` |
| Go to previous section | Alt+, | `arr.secPrev` |
| Loop selected section | Alt+L (arrangement) | `arr.secLoopSel` |
| Keep loop… |  | `loop.keep` |
| List of sections, markers and kept loops… |  | `arr.places` |
| Jump to next section or marker |  | `transport.nextMark` |
| Jump to previous section or marker |  | `transport.prevMark` |
| Marquee: play only what is in it | Alt+Space | `range.play` |
| Skip the loop range when playing (on or off) |  | `arrange.skip` |
| Flip between mix and reference | Shift+X | `ref.flip` |
| Next listening mode (stereo, mono, side, sub, small speaker) |  | `ref.mode` |
| Loop the loudest 8 bars (each reference at its loudest part) |  | `ref.loopLoud` |
| MIDI clock and time code… |  | `midi.sync` |
| Audio time code… |  | `ltc.sync` |
| Ableton Link… |  | `link.panel` |
| Record computer audio |  | `rec.computer` |
| Stop all sound (panic) |  | `transport.panic` |
| Restart audio engine |  | `audio.restart` |
| Go to bar… |  | `transport.goToBar` |
| Song plays while recording computer audio |  | `rec.computerSong` |
| Play / stop | Space | `transport.play` |
| Play on from where it stopped / stop | Shift+Space | `transport.continue` |
| Loop the selection (nothing selected: loop on / off) | Cmd/Ctrl+L | `loop.selection` |
| Select what is in loop | Cmd/Ctrl+Shift+L | `loop.select` |
| Previous marker, clip edge or hit (transient) | Alt+← / Cmd/Ctrl+← (arrangement) | `nav.hitPrev` |
| Next marker, clip edge or hit (transient) | Alt+→ / Cmd/Ctrl+→ (arrangement) | `nav.hitNext` |
| Select back to the previous hit (transient) or clip edge | Alt+Shift+← / Cmd/Ctrl+Shift+← (arrangement) | `nav.hitPrevSel` |
| Select on to the next hit (transient) or clip edge | Alt+Shift+→ / Cmd/Ctrl+Shift+→ (arrangement) | `nav.hitNextSel` |
| Play (from the playhead; playing already: goes on) |  | `transport.start` |
| Pause: stop, the playhead stays where the song is |  | `transport.pause` |
| Play / pause (goes on from where it stopped) |  | `transport.playPause` |
| Stop; stopped already: back to start |  | `transport.stopHome` |
| Go to end of song |  | `transport.toEnd` |
| Back a bar |  | `transport.barBack` |
| Forward a bar |  | `transport.barForward` |
| Back four bars |  | `transport.barsBack` |
| Forward four bars |  | `transport.barsForward` |
| Back a grid step |  | `transport.stepBack` |
| Forward a grid step |  | `transport.stepForward` |
| Go to the start of the loop (left locator) |  | `transport.loopStart` |
| Go to the end of the loop (right locator) |  | `transport.loopEnd` |
| Play from start of selection |  | `transport.playSel` |
| Play from end of selection |  | `transport.playSelEnd` |
| Go to start of selection |  | `transport.toSel` |
| Go to end of selection |  | `transport.toSelEnd` |
| Play loop from its start |  | `transport.playLoop` |
| Play from the left edge of the view |  | `transport.playView` |
| Put the loop around the selection (it stays off or on) |  | `loop.locators` |
| Loop bars of selection |  | `loop.selBars` |
| Loop selection and play it |  | `loop.selPlay` |
| Loop starts at playhead |  | `loop.setStart` |
| Loop ends at playhead |  | `loop.setEnd` |
| Move loop back by its length |  | `loop.earlier` |
| Move loop on by its length |  | `loop.later` |
| Move loop back a bar |  | `loop.earlierBar` |
| Move loop on a bar |  | `loop.laterBar` |
| Loop half as long |  | `loop.half` |
| Loop twice as long |  | `loop.double` |
| Go to marker 1 |  | `marker.go1` |
| Set marker 1 at the playhead |  | `marker.set1` |
| Go to marker 2 |  | `marker.go2` |
| Set marker 2 at the playhead |  | `marker.set2` |
| Go to marker 3 |  | `marker.go3` |
| Set marker 3 at the playhead |  | `marker.set3` |
| Go to marker 4 |  | `marker.go4` |
| Set marker 4 at the playhead |  | `marker.set4` |
| Go to marker 5 |  | `marker.go5` |
| Set marker 5 at the playhead |  | `marker.set5` |
| Go to marker 6 |  | `marker.go6` |
| Set marker 6 at the playhead |  | `marker.set6` |
| Go to marker 7 |  | `marker.go7` |
| Set marker 7 at the playhead |  | `marker.set7` |
| Go to marker 8 |  | `marker.go8` |
| Set marker 8 at the playhead |  | `marker.set8` |
| Go to marker 9 |  | `marker.go9` |
| Set marker 9 at the playhead |  | `marker.set9` |
| Add a marker at the playhead and name it |  | `marker.addNamed` |
| Rename marker (the last one up to the playhead) |  | `marker.rename` |
| Delete marker (the last one up to the playhead) |  | `marker.delete` |
| Tempo 1 BPM faster |  | `tempo.up` |
| Tempo 1 BPM slower |  | `tempo.down` |

## Audio

| Command | Key | Id |
|---|---|---|
| Spectrum view of clip |  | `audio.spectral` |
| Spectral: delete selection |  | `audio.spectralDelete` |
| Spectral: extract the selection to a new track |  | `audio.spectralExtract` |
| Spectral: heal selection |  | `audio.spectralHeal` |
| Spectral: find instrument in selection |  | `audio.spectralFind` |

## Clip

| Command | Key | Id |
|---|---|---|
| Audio Clip device |  | `clip.device` |
| Remove silence… |  | `clip.stripSilence` |
| Consolidate… |  | `clip.consolidate` |
| Slice to drum pads |  | `clip.toDrumPads` |

## Live

| Command | Key | Id |
|---|---|---|
| Live: the part you are in goes round until you choose another | Shift+L | `live.on` |
| Live: play part 1 |  | `live.part.1` |
| Live: play part 2 |  | `live.part.2` |
| Live: play part 3 |  | `live.part.3` |
| Live: play part 4 |  | `live.part.4` |
| Live: play part 5 |  | `live.part.5` |
| Live: play part 6 |  | `live.part.6` |
| Live: play part 7 |  | `live.part.7` |
| Live: play part 8 |  | `live.part.8` |
| Live: play part 9 |  | `live.part.9` |
| Live: Stage window, large part buttons, countdown, macros and pad |  | `live.stage` |
| Live: the Fill on or off, off by itself at the next part |  | `live.fill` |
| Live: next part |  | `live.next` |
| Live: part before |  | `live.prev` |
| Live: stay in this part |  | `live.cancel` |
| Live: hold the selected track in its part |  | `live.hold` |
| Live: let go of every held track |  | `live.release` |
| Live: a part takes over on the next bar |  | `live.when.bar` |
| Live: a part takes over on the next beat |  | `live.when.beat` |
| Live: a part takes over at the end of the part |  | `live.when.end` |
| Live: a part takes over at once |  | `live.when.now` |
| Live: new empty part of 4 bars beside the song |  | `live.new.4` |
| Live: new empty part of 8 bars beside the song |  | `live.new.8` |
| Live: new empty part of 16 bars beside the song |  | `live.new.16` |
| Live: copy this part beside song |  | `live.copy` |
| Live: this part goes round until you choose another |  | `live.times.0` |
| Live: this part plays 1 time, then the next |  | `live.times.1` |
| Live: this part plays 2 times, then the next |  | `live.times.2` |
| Live: this part plays 4 times, then the next |  | `live.times.4` |
| Live: the set list, several songs in a row for a show |  | `set.list` |
| Live: next song of set | Shift+N | `set.next` |
| Live: song before in set |  | `set.prev` |
| Live: add this song to the set list |  | `set.addSong` |
| Live: stop after this part instead of the next one |  | `live.thenStop` |
| Live: store mix in this part |  | `live.mix.store` |
| Live: choose knobs this part holds |  | `live.mix.choose` |
| Live: record what you play as a new song |  | `live.record` |
| Live: record layers into the part, one a round |  | `live.layers` |
| Live: make a song of what was just played |  | `live.keep` |
| Live: split layers by play style |  | `live.splitStyles` |
| Live: Record makes layers when a track is armed, else a new song |  | `live.recordTo.auto` |
| Live: Record makes always a new song, with what you play on the armed tracks |  | `live.recordTo.song` |
| Live: Record makes always layers into the part |  | `live.recordTo.part` |
| Live: ready check, then go live |  | `live.ready` |
| Room correction |  | `room.correct` |
| Headphone correction |  | `head.correct` |
| Listening microphone |  | `live.listenAlong` |

## Mixer

| Command | Key | Id |
|---|---|---|
| Nudge selected channel earlier (1 ms) |  | `lt.nudgeEarly` |
| Nudge selected channel later (1 ms) |  | `lt.nudgeLate` |
| Nudge reset for selected channel |  | `lt.nudgeReset` |
| Channel presets… |  | `mixer.channelPresets` |

## Arrange

| Command | Key | Id |
|---|---|---|
| Phrases and DJ check |  | `arr.phrases` |
| Build designer… |  | `arr.build` |

## Mix

| Command | Key | Id |
|---|---|---|
| Start my mix (levels, EQ and dynamics to accept) |  | `mix.start` |
| Fit to headroom (the loudest moments and the tracks behind them) |  | `mix.mfit` |
| Master chain: hear each effect, and what clippers and limiters take off |  | `mix.chain` |

## Film

| Command | Key | Id |
|---|---|---|
| Add film… |  | `video.open` |
| Film and its steps |  | `video.show` |
| Film picture |  | `video.picture` |
| Mark a moment in film here |  | `video.moment` |
| Find cuts of film |  | `video.cuts` |
| Find tempo that fits film |  | `video.fit` |
| Bend tempo so musts land |  | `video.bend` |
| Add film's sound |  | `video.sound` |
| Put mix into film… |  | `video.export` |
| Cue sheet… |  | `video.cueSheet` |
| Add practice film |  | `video.practice` |
| Room for speech |  | `video.room` |
| Copy notes for editor |  | `video.notes` |
| Music for film: Take A |  | `video.takeA` |
| Music for film: Take B |  | `video.takeB` |
| Music for film: Take C |  | `video.takeC` |
| New cut of film… |  | `video.newCut` |
| Selected track stays with film |  | `video.lockTrack` |

## Tracks

| Command | Key | Id |
|---|---|---|
| Track presets… |  | `track.presets` |

## Sound

| Command | Key | Id |
|---|---|---|
| Connect main device by itself: on or off |  | `audio.byRank` |
| ASIO: driver settings, or use sound card's ASIO driver |  | `audio.asio` |
| Look for sound cards again |  | `audio.refresh` |
| Howl guard |  | `audio.howlguard` |
| Freeze howl guard |  | `audio.howlFreeze` |
| Undo howl notch |  | `audio.howlUndo` |
| Howl guard change log |  | `audio.howlLog` |
| Last howl warning was wrong |  | `audio.howlWrong` |
| A howl was missed |  | `audio.howlMissed` |
| Stop all sound |  | `audio.panic` |
| Restart audio engine |  | `audio.restartEngine` |
| Test tone on or off |  | `audio.tone` |
| Measure recording delay |  | `audio.measure` |
| Measure key to ear |  | `audio.keyDelay` |
| Set the recording delay to what was measured |  | `audio.useMeasured` |
| Test input |  | `audio.testInput` |
| Output: normal level |  | `audio.normalLevel` |
| Use Listening setup |  | `audio.setupListen` |
| Use Recording setup |  | `audio.setupRecord` |
| Fill Recording setup by itself |  | `audio.setupAuto` |
| Use recommended sound card settings |  | `audio.recommended` |
| Back to listening level |  | `audio.listenLevel` |
| Sound card's own volume at 100 % |  | `audio.volumeFull` |
| Compare two filters blind |  | `audio.filterTest` |
| Several sound cards |  | `audio.cards` |
| Speakers |  | `audio.speakers` |

## Notes

| Command | Key | Id |
|---|---|---|
| Quantize notes | Cmd/Ctrl+U / Q (note editor) | `note.quantize` |
| Quantize window… | Cmd/Ctrl+Shift+U / Alt+Q / Shift+Q (note editor) | `note.quantizeWindow` |
| Duplicate notes |  | `note.duplicate` |
| Mute selected notes | 0 (note editor) | `note.mute` |
| Fold: only the key's rows and the rows that hold notes | F (note editor) | `note.fold` |
| Select tool | 1 (note editor) | `note.tool1` |
| Draw tool | 3 / P (note editor) | `note.tool2` |
| Paint tool | 2 (note editor) | `note.tool3` |
| Velocity tool | 6 (note editor) | `note.tool4` |
| Erase tool | 4 / D (note editor) | `note.tool5` |
| Slice tool | 5 / C (note editor) | `note.tool6` |
| Mute tool | 7 / T (note editor) | `note.tool7` |
| Hand tool | 8 (note editor) | `note.tool8` |
| Zoom tool | 9 (note editor) | `note.tool9` |
| Listen tool | Y (note editor) | `note.tool10` |
| Slide tool | G (note editor) | `note.tool11` |
| Draw mode on / off (the note editor's Draw tool) | B (note editor) | `note.drawMode` |
| Invert note selection | Cmd/Ctrl+Shift+A (note editor) | `note.invert` |
| Select previous note | Alt+← (note editor) | `note.selPrev` |
| Select next note | Alt+→ (note editor) | `note.selNext` |
| Add previous note to selection |  | `note.selPrevAdd` |
| Add next note to selection |  | `note.selNextAdd` |
| Select nearest higher note | Alt+↑ (note editor) | `note.selUp` |
| Select nearest lower note | Alt+↓ (note editor) | `note.selDown` |
| Selected notes louder (velocity up) | Cmd/Ctrl+↑ (note editor) | `note.velUp` |
| Selected notes softer (velocity down) | Cmd/Ctrl+↓ (note editor) | `note.velDown` |
| Note editor: whole clip in view | W (note editor) | `note.fitWidth` |
| Note editor: notes fill height | H (note editor) | `note.fitHeight` |
| Note editor: zoom to selected notes | Z (note editor) | `note.zoomSel` |
| Note editor: zoom to the selected notes and back (none selected: the whole clip) |  | `note.zoomToggle` |
| Note editor: zoom back | X (note editor) | `note.zoomBack` |
| Selected notes up a semitone |  | `note.up` |
| Selected notes down a semitone |  | `note.down` |
| Selected notes up an octave |  | `note.octUp` |
| Selected notes down an octave |  | `note.octDown` |
| Selected notes back a grid step |  | `note.left` |
| Selected notes on a grid step |  | `note.right` |
| Selected notes back by 1/64 note |  | `note.leftFine` |
| Selected notes on by 1/64 note |  | `note.rightFine` |
| Selected notes back a beat |  | `note.leftBeat` |
| Selected notes on a beat |  | `note.rightBeat` |
| Selected notes back a bar |  | `note.leftBig` |
| Selected notes on a bar |  | `note.rightBig` |
| Selected notes a grid step shorter |  | `note.shorter` |
| Selected notes a grid step longer |  | `note.longer` |
| Copy selected notes |  | `note.copy` |
| Cut selected notes |  | `note.cut` |
| Paste notes |  | `note.paste` |
| Select no note |  | `note.selectNone` |
| Select highest notes |  | `note.selTop` |
| Select lowest notes |  | `note.selLow` |
| Join notes of one key |  | `note.glue` |
| Chop notes on grid |  | `note.chop` |
| Legato: every note reaches next one |  | `note.legato` |
| Strum chords |  | `note.strum` |
| Arpeggiate chords |  | `note.arpeggiate` |
| Shuffle pitches of notes |  | `note.shufflePitch` |
| Shuffle velocities of notes |  | `note.shuffleVel` |
| Shuffle lengths of notes |  | `note.shuffleLen` |
| Speed up or slow down notes |  | `note.speed` |
| Flam and grace notes |  | `note.flam` |
| Type velocity of selected notes | Cmd/Ctrl+Alt+V (note editor) | `note.typeVelocity` |
| Humanize notes |  | `note.humanize` |
| Flip notes upside down |  | `note.flip` |
| Quantize notes halfway |  | `note.quantHalf` |
| Back to timing as played |  | `note.unquantize` |
| Split notes at playhead |  | `note.split` |
| Note editor: grid on / off |  | `note.snap` |
| Step input on / off |  | `note.stepIn` |
| Chords window |  | `note.chords` |
| Note editor: zoom in on time |  | `note.zoomIn` |
| Note editor: zoom out on time |  | `note.zoomOut` |
| Note editor: taller rows |  | `note.rowsTaller` |
| Note editor: lower rows |  | `note.rowsLower` |

1001 commands.
