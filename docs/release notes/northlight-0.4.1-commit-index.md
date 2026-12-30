# Northlight 0.4.1 commit index

**December 30, 2026 update.** See the [release notes](release-0.4.1.md#december-30-update) for player changes and [the revision range since December 28](https://github.com/aphelion105/northlight/compare/67e5cf22acacd78f6130e27e1b3736ed82551e5e...v0.4.1) for the code behind the refreshed downloads.

[Fork history by day](northlight-0.4.1-commit-history.md) · [Feature and package comparison](northlight-0.4.1-vs-lepola-0.3.218.md) · [Latest package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)

**December 25, 2026 snapshot.** The counts below refer to [`22a33717`](https://github.com/aphelion105/northlight/commit/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b). See the [0.4.1 release notes](release-0.4.1.md) for later updates under the same tag.

The December 25 packages add [rain puddles, shoreline ripples and underwater lighting](../changelog.md#rain-puddles-and-underwater-lighting-2026-12-25). The December 24 packages include [Dalaran shadows, moving water and x86 memory changes](../changelog.md#dalaran-shadows-and-moving-water-2026-12-24). The earlier December 24 update covers [Dalaran lighting, water and lamp shadows](../changelog.md#dalaran-lighting-water-and-shadow-updates-2026-12-24). The December 22 packages include [ghost, shadow and x64 fixes](../changelog.md#ghosts-and-lighting-2026-12-22). Earlier updates cover [weather and Vulkan compatibility](../changelog.md#weather-and-vulkan-compatibility-2026-12-21), [first launch and settings](../changelog.md#first-launch-and-settings-2026-12-21), [crowds and capture stability](../changelog.md#crowds-and-capture-stability-2026-12-21) and [client optimizations and Vulkan fog](../changelog.md#client-optimizations-and-vulkan-fog-2026-12-20).

The index covers public GitHub releases with downloadable packages in both repositories, including prereleases. The linked fork history and the upstream lists below each include merge commits and count every exclusive commit once. Counts use Git commit IDs. Two commits can carry equivalent changes.

The two release trees share a common ancestor, [`e19ffee6`](https://github.com/aphelion105/northlight/commit/e19ffee601acbad2b991917109bcb6d8b2f7d5ca). All seven December 25 archives used the same revision. The comparison uses lepola’s [0.3.218 beta](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0) at [`6d69aef5`](https://github.com/lepola/northlight/commit/6d69aef57f87516dca806f4459b865f21861e611).

| Published release history | Exclusive commits |
| --- | ---: |
| aphelion105 releases through the December 25 build of 0.4.1 | 1,715 |
| lepola releases through the 0.3.218 + Tideglass 0.2.0 beta | 140 |

The two release trees account for all 1,715 aphelion105 commits and 133 lepola commits. The seven remaining lepola commits come from the separate 0.3.189 prerelease branch.

This command compares the complete source trees of these two releases.

```text
git diff 6d69aef57f87516dca806f4459b865f21861e611 22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b
```

## Published release revisions

Each row counts commits reachable from the listed revision and absent from every published release of the other repository as of December 25. The counts overlap across tags, so adding the rows would count some commits more than once.

| Published release | Source revision | Exclusive commits |
| --- | --- | ---: |
| aphelion105 v0.4.1 (December 25) | [`22a33717`](https://github.com/aphelion105/northlight/tree/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b) | 1,715 |
| [aphelion105 v0.3.218.17](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.17) | [`b0845f3f`](https://github.com/aphelion105/northlight/commit/b0845f3f4206388267046d496824116e378eda88) | 852 |
| [aphelion105 v0.3.218.16](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.16) | [`af5c8ff9`](https://github.com/aphelion105/northlight/commit/af5c8ff96ae91fc801f598bc86738e6a7f09d8ee) | 851 |
| [aphelion105 v0.3.218.15](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.15) | [`79bee966`](https://github.com/aphelion105/northlight/commit/79bee966a979fb998db8b984da1d95cc03580ee7) | 835 |
| [aphelion105 v0.3.218.14](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.14) | [`75742188`](https://github.com/aphelion105/northlight/commit/75742188328a558c06f575485ba2a6ca2cb0e148) | 797 |
| [aphelion105 v0.3.218.13](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.13) | [`aba04b2c`](https://github.com/aphelion105/northlight/commit/aba04b2c818d8606fa227142e9b8ca6944f045ea) | 770 |
| [aphelion105 v0.3.218.12](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.12) | [`52982ed5`](https://github.com/aphelion105/northlight/commit/52982ed59ea031c4f2620db9a3cd3eb69c083c9d) | 769 |
| [aphelion105 v0.3.218.10](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.10) | [`b86cca40`](https://github.com/aphelion105/northlight/commit/b86cca40c2cc0c09b566e6cccbc506732387235f) | 756 |
| [aphelion105 v0.3.218.9](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.9) | [`18289c4b`](https://github.com/aphelion105/northlight/commit/18289c4bb2006cf4e6dee09cfaee7c91f263a97d) | 752 |
| [aphelion105 v0.3.218.8](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.8) | [`11a53c09`](https://github.com/aphelion105/northlight/commit/11a53c0910fc50b5ba72555443343ca85d548b0a) | 751 |
| [aphelion105 v0.3.218.7](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.7) | [`ad06f6aa`](https://github.com/aphelion105/northlight/commit/ad06f6aa556abd9a95e9470b3866127a7289b90c) | 749 |
| [aphelion105 v0.3.218.6-interior-color](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.6-interior-color) | [`12b96df9`](https://github.com/aphelion105/northlight/commit/12b96df90a22859e1f4b8bb38023728337b705e0) | 748 |
| [aphelion105 v0.3.218.6](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.6) | [`fcfe516d`](https://github.com/aphelion105/northlight/commit/fcfe516d3096c87f72f7a68142ea319af14fceb2) | 747 |
| [aphelion105 v0.3.218.5](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.5) | [`418c3f34`](https://github.com/aphelion105/northlight/commit/418c3f34acd6289b9d884e608a48c8f6e9eda897) | 746 |
| [aphelion105 v0.3.218.4](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.4) | [`43c9f510`](https://github.com/aphelion105/northlight/commit/43c9f510d3b46b9cfec3f43f4f86cf3cdde3a144) | 745 |
| [aphelion105 v0.3.218.3](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.3) | [`e9b7239d`](https://github.com/aphelion105/northlight/commit/e9b7239d4b437b87926b7d9d999f9a4c2d89fa10) | 717 |
| [aphelion105 v0.3.218.2](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.2) | [`ff2529a7`](https://github.com/aphelion105/northlight/commit/ff2529a76985f1c11d55be3678079b69d70dc739) | 715 |
| [aphelion105 v0.3.218.1](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.1) | [`bad14b17`](https://github.com/aphelion105/northlight/commit/bad14b173b873be0401b39c5b288dcf97aef0df1) | 714 |
| [aphelion105 v0.3.218](https://github.com/aphelion105/northlight/releases/tag/v0.3.218) | [`acaa4ccb`](https://github.com/aphelion105/northlight/commit/acaa4ccb701312a48ea643220c054851d2055268) | 713 |
| [lepola v0.3.218-tideglass-0.2.0](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0) | [`6d69aef5`](https://github.com/lepola/northlight/commit/6d69aef57f87516dca806f4459b865f21861e611) | 133 |
| [lepola v0.3.217-tideglass-0.1.0](https://github.com/lepola/northlight/releases/tag/v0.3.217-tideglass-0.1.0) | [`920a7602`](https://github.com/lepola/northlight/commit/920a76028cb7162868ec7833427e85cd1aba4a39) | 36 |
| [lepola v0.3.216](https://github.com/lepola/northlight/releases/tag/v0.3.216) | [`36619441`](https://github.com/lepola/northlight/commit/366194414331b2cd9cc9750b1f7fd24c93b5291e) | 0 |
| [lepola v0.3.215](https://github.com/lepola/northlight/releases/tag/v0.3.215) | [`613fb1e4`](https://github.com/lepola/northlight/commit/613fb1e4dcd80eed76cc1d8ec0701aabd1281b30) | 0 |
| [lepola v0.3.214](https://github.com/lepola/northlight/releases/tag/v0.3.214) | [`b60d312b`](https://github.com/lepola/northlight/commit/b60d312ba0c0a25ce419fa9c2ea125851f676dfd) | 0 |
| [lepola v0.3.213-pre](https://github.com/lepola/northlight/releases/tag/v0.3.213-pre) | [`39897f25`](https://github.com/lepola/northlight/commit/39897f2528ab26f22b608cbde4fe7fbd783187b2) | 0 |
| [lepola v0.3.212](https://github.com/lepola/northlight/releases/tag/v0.3.212) | [`e50141d7`](https://github.com/lepola/northlight/commit/e50141d7274597deaef94e73dabab2436c13fe1b) | 0 |
| [lepola v0.3.211](https://github.com/lepola/northlight/releases/tag/v0.3.211) | [`9c6909b5`](https://github.com/lepola/northlight/commit/9c6909b53f1911d82ac2611e7a423615ec4596bf) | 0 |
| [lepola v0.3.207](https://github.com/lepola/northlight/releases/tag/v0.3.207) | [`3c59070a`](https://github.com/lepola/northlight/commit/3c59070a1d526b99e67dbb4f683872c58a86d6d8) | 0 |
| [lepola v0.3.205](https://github.com/lepola/northlight/releases/tag/v0.3.205) | [`b1127821`](https://github.com/lepola/northlight/commit/b1127821fc27294c85508514254361108d7e75d4) | 0 |
| [lepola v0.3.200-pre1](https://github.com/lepola/northlight/releases/tag/v0.3.200-pre1) | [`ceac9ea4`](https://github.com/lepola/northlight/commit/ceac9ea4a4675ff52c9b027e26aa372fe12386a4) | 0 |
| [lepola v0.3.192](https://github.com/lepola/northlight/releases/tag/v0.3.192) | [`7de51c8e`](https://github.com/lepola/northlight/commit/7de51c8e9ec6aae7187ebac8052f366b853e5d35) | 0 |
| [lepola v0.3.192-pre](https://github.com/lepola/northlight/releases/tag/v0.3.192-pre) | [`b6eac722`](https://github.com/lepola/northlight/commit/b6eac722f9ba83c54f04c98c584df7c91ff514fb) | 0 |
| [lepola v0.3.191](https://github.com/lepola/northlight/releases/tag/v0.3.191) | [`b6eac722`](https://github.com/lepola/northlight/commit/b6eac722f9ba83c54f04c98c584df7c91ff514fb) | 0 |
| [lepola v0.3.189-pre1](https://github.com/lepola/northlight/releases/tag/v0.3.189-pre1) | [`b276a7eb`](https://github.com/lepola/northlight/commit/b276a7ebb916c244854869537e8e73165d4a0210) | 7 |
| [lepola v0.3.187](https://github.com/lepola/northlight/releases/tag/v0.3.187) | [`99f426a4`](https://github.com/lepola/northlight/commit/99f426a4283c59132e5f6c26f19edc348e0e93a7) | 0 |
| [lepola v0.3.184](https://github.com/lepola/northlight/releases/tag/v0.3.184) | [`264c6012`](https://github.com/lepola/northlight/commit/264c60122d5e5940c05eee2bf83958401ead28c2) | 0 |
| [lepola v0.3.183](https://github.com/lepola/northlight/releases/tag/v0.3.183) | [`f6e29f98`](https://github.com/lepola/northlight/commit/f6e29f98232665dd83965e6896e213fa4a0d8669) | 0 |
| [lepola v0.3.175](https://github.com/lepola/northlight/releases/tag/v0.3.175) | [`a8cb9177`](https://github.com/lepola/northlight/commit/a8cb917737f4d6d567b9702d00a42c93d28b30e7) | 0 |
| [lepola v0.3.173](https://github.com/lepola/northlight/releases/tag/v0.3.173) | [`bd3a2c33`](https://github.com/lepola/northlight/commit/bd3a2c33bf296397654dd718396aeafaf5a40be2) | 0 |
| [lepola v0.3.169](https://github.com/lepola/northlight/releases/tag/v0.3.169) | [`8329aef1`](https://github.com/lepola/northlight/commit/8329aef11b0c89837943b9ff34b8dac3dededdfa) | 0 |
| [lepola v0.3.168](https://github.com/lepola/northlight/releases/tag/v0.3.168) | [`e30a0584`](https://github.com/lepola/northlight/commit/e30a0584192f5d02f81ad67037a8fad137c51fce) | 0 |
| [lepola v0.3.167](https://github.com/lepola/northlight/releases/tag/v0.3.167) | [`aee2450b`](https://github.com/lepola/northlight/commit/aee2450b1197018b252b78a7ff6f0704918b5fef) | 0 |

## Commits exclusive to aphelion105 releases

[Browse all 1,715 commits by day](northlight-0.4.1-commit-history.md) for a description of each change and a link to its diff. The [original subjects](https://github.com/aphelion105/northlight/blob/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b/docs/release%20notes/northlight-0.4.1-commit-index.md#commits-exclusive-to-aphelion105-releases) remain available in the December 25 release snapshot.

## Commits exclusive to lepola 0.3.218

- [6d69aef5](https://github.com/lepola/northlight/commit/6d69aef57f87516dca806f4459b865f21861e611) Add the public beta banner for the release page
- [0f09a90b](https://github.com/lepola/northlight/commit/0f09a90ba89d5b4a13161ea28059511d930479e2) Say this beta was updated and played on native Windows
- [939b032c](https://github.com/lepola/northlight/commit/939b032c35958f98e416ccd7d5811fcfc06f200b) Name the optional looks in the package readme
- [f3e31552](https://github.com/lepola/northlight/commit/f3e3155265f77fcbd1a9b3f466a93de8c8de2fb6) Set the Linux launcher steps apart in the installer's closing lines
- [d0a9dfab](https://github.com/lepola/northlight/commit/d0a9dfabed89470ff358b5a53d13fe7532245916) Lay the installer out in named steps with numbered parts and one closing block, and leave file details to the log
- [ae63c35e](https://github.com/lepola/northlight/commit/ae63c35ea598f90ab1ff4ef0a9941c3eaa6bee98) Say the experimental sky is untested with most HD skies, without naming one zone
- [1a6eb3d3](https://github.com/lepola/northlight/commit/1a6eb3d336c9d3acdc6eca66299655190097c68e) Say why the experimental sky names Tirisfal, and show the checkout's own version and the update from the last release in the installer transcript
- [ef385fe6](https://github.com/lepola/northlight/commit/ef385fe698758bfa827e53c136b68c48be3688ff) Show the real update, 0.3.218 + 0.2.0, in the installer transcript
- [0b294178](https://github.com/lepola/northlight/commit/0b29417868f9888530febbeda11c1c6efe809c05) Leave the looks' colour tables out of the packages: the renderer bakes them as a region is entered
- [637b4bbe](https://github.com/lepola/northlight/commit/637b4bbe17db44b8d8705a216bdab4d0751c43f0) Bring the player instructions to 0.3.218 + 0.2.0: the Ultra preset, updating over the first beta, and installing without Tideglass
- [c8ebe4cd](https://github.com/lepola/northlight/commit/c8ebe4cd01741674741f197691103804f748394d) Renderer 0.3.218
- [01db5a97](https://github.com/lepola/northlight/commit/01db5a970848df480919ced725005fd440f387ee) Refresh the bundled Tideglass core: 0.2.0
- [24d27e24](https://github.com/lepola/northlight/commit/24d27e24c73a2697e82a9c9bb7267f545936a96d) Refresh the bundled Tideglass core: cave lighting, the lava bank and reflection edges restored, slime tuned
- [5883a0d9](https://github.com/lepola/northlight/commit/5883a0d9c3c921fa0fdf2be6b3c356788ecb8e38) Build the renderer without the Tideglass bridge with --no-tideglass
- [40ce9c26](https://github.com/lepola/northlight/commit/40ce9c26b5a322a75c835ab6314b57d9cb0c2ddf) Keep the fog, scenery repairs and model handling when the installer leaves Tideglass out: only the water goes
- [fe7092f8](https://github.com/lepola/northlight/commit/fe7092f8d5755e63f9f376ac7c1e9c2a392480f0) Title the Overview's look card for the world alone when Tideglass is not installed, and preview the menu that way
- [5aaefe57](https://github.com/lepola/northlight/commit/5aaefe57b35c881d93b5803e8116b66f4237eab7) Let the installer leave the Tideglass water out with --no-tideglass, and keep that choice on later runs
- [8df2678d](https://github.com/lepola/northlight/commit/8df2678d8f3904152525239ec697d3207a1c5cd3) Join the actor worker first at shutdown again, and list the six regional appearance tests for the full suite
- [b1427af1](https://github.com/lepola/northlight/commit/b1427af1fbe6ce82e4ab13c73655087e6ef5bfaa) Refresh the bundled Tideglass core: slime's waves from the terrain shore, canals with the glow alone
- [831998a3](https://github.com/lepola/northlight/commit/831998a3afd6e3aeeed152561aae6f6b9abc6ad1) Quote the map name in the regional appearance log line and bring five checks up to date with regional grading
- [baae763a](https://github.com/lepola/northlight/commit/baae763a29d09080d5e6223bfb2c01e882fa399b) Ship Atmospheric's colour tables ready-made beside Vibrant's, a pack to each look
- [8644f032](https://github.com/lepola/northlight/commit/8644f032244d8047352c1e64d279b2c811cc8eab) Refresh the bundled Tideglass core: slime's edge glow and regional edge, the source folders, and the work since the last export
- [a146f809](https://github.com/lepola/northlight/commit/a146f80909d8fc3de192cdcdcaa4b72186b4d5a6) Say that a region's slime strength brings its colour and glow
- [8d16e717](https://github.com/lepola/northlight/commit/8d16e717a98af32aa632ca6605605937f1ade994) Rebuild the Atmospheric look from the current intents, with their fog tints
- [3e8422db](https://github.com/lepola/northlight/commit/3e8422db1c0a10919c2e3e5046c8cc5d1a0edc20) Let the menu preview right-click and drag from an offset
- [a9124383](https://github.com/lepola/northlight/commit/a9124383b8a10f05f6b817c2bde5e97c68d0920a) Edit a curve in the settings window by adding, dragging and removing points and their handles
- [14188fce](https://github.com/lepola/northlight/commit/14188fcec8dac9063b1de1b9512caa6f672fd94f) Give tone curves up to ten free points with handles, beside the five levels older looks wrote
- [829f44d6](https://github.com/lepola/northlight/commit/829f44d607ead7bc26df721ac49b698c484a7a1c) Give regional fog a tint and a brightness for Daylight, Dusk and Night
- [15699266](https://github.com/lepola/northlight/commit/1569926602ca474014b3639b03157e12b4f342d9) Bundle the Atmospheric look beside Vibrant, unjudged
- [6982e4a9](https://github.com/lepola/northlight/commit/6982e4a9a4b0cec4aa1a84df4c3cc81513ea4ffc) Save, replace and delete appearance presets from the settings menu
- [6466c396](https://github.com/lepola/northlight/commit/6466c396a80a6deafa7033e16d585fbf77285eb7) Let the menu preview click a control that has no label of its own
- [3675f52d](https://github.com/lepola/northlight/commit/3675f52d2a23b171b2fec1a1045ea1453e81526b) Build the Tideglass core from every source under its folders
- [86cd86e5](https://github.com/lepola/northlight/commit/86cd86e52abb637434af0d6dbe69f5f7ea66705c) Recognise an existing install and update it in place
- [179e2a4a](https://github.com/lepola/northlight/commit/179e2a4ac2d766942cf4ba530b890ebd5f98dfb2) Blend the regional grades at the light tables' hours
- [57f50333](https://github.com/lepola/northlight/commit/57f503336c8007f9fa8921f13918de1a181127fd) Add cyan and magenta colour ranges and reorganise the settings menu
- [40b4e618](https://github.com/lepola/northlight/commit/40b4e618a75d80638e02f5b00366b175c5a93fa8) Repair test pins left stale by regional grading
- [caa7fa05](https://github.com/lepola/northlight/commit/caa7fa05d8c58be5b68924806b457c6c9f603221) Explain sharing edited regional looks with bundled colour tables
- [e218da40](https://github.com/lepola/northlight/commit/e218da403a83b6a27dee73b8fe3eebfc05439a2d) Load bundled regional LUTs asynchronously
- [b6e3aabf](https://github.com/lepola/northlight/commit/b6e3aabf59be18d1eb4a43b2f3e76dfa9bb5de32) Move LUT pack producer into source tree
- [98052797](https://github.com/lepola/northlight/commit/98052797ee01b36735457c53583c1d2bd0c5d654) Snapshot LUT inputs before baking
- [8bcba801](https://github.com/lepola/northlight/commit/8bcba8014c848aeeff40bb4333580d184dade46d) Package the shipped Vibrant LUT tables
- [f4c38e78](https://github.com/lepola/northlight/commit/f4c38e7891ac9d1c0305a9fe63164a2f6afaa66a) Add regional LUT pack reader format
- [b158ae04](https://github.com/lepola/northlight/commit/b158ae0473f65193cb2cfef203b25ef6c06dceae) Version regional LUT bake math
- [d2e266d8](https://github.com/lepola/northlight/commit/d2e266d88a26c381792915c345c2a3c7d4c9e057) Explain how regional looks blend through the game clock
- [35f1de65](https://github.com/lepola/northlight/commit/35f1de652085d7c2a065866b3a73cdbeb4ab6f09) Add regional colour grading runtime
- [5270abf4](https://github.com/lepola/northlight/commit/5270abf4073c5fbf9254c098092c13dde5a19efe) Tune the snowy Dun Morogh nights and Loch Modan paths
- [867ff094](https://github.com/lepola/northlight/commit/867ff094445fff801b6d8e699ab6aea8dc80e18a) Add west region selective looks to Vibrant
- [0d85b357](https://github.com/lepola/northlight/commit/0d85b357438bf6cfc7181b15ee2895ecf85bff68) Guard selective LUT near neutral axis
- [35802dee](https://github.com/lepola/northlight/commit/35802dee21789e0c82972ec1c8a614d8fd7f2ed4) Add regional Dusk and selective controls
- [5aaef48f](https://github.com/lepola/northlight/commit/5aaef48f72b9352f364986a16283188670d5259e) Use the explicit client cache when testing regional profiles
- [59b8cc67](https://github.com/lepola/northlight/commit/59b8cc670f41c15731df88ee014b869c80beea9c) Add regional daylight dusk night grade presets
- [6065ac0f](https://github.com/lepola/northlight/commit/6065ac0f23467d043c6a74ed0fda1028409352f6) Tune regional evening light and Eastern Kingdoms colours from clean frames
- [dafb16b8](https://github.com/lepola/northlight/commit/dafb16b85537e0465909b5cf91cb1cb923ec005f) Add regional colour grade bake
- [d7702f0c](https://github.com/lepola/northlight/commit/d7702f0cbcc5cddca6d2450c528d31c652c74f18) Keep shadow deepening local to authored regions
- [a6b95e63](https://github.com/lepola/northlight/commit/a6b95e637a03b8944e3824c2165e19b75707ca25) Describe terrain and live-area precedence for personal looks
- [92acb601](https://github.com/lepola/northlight/commit/92acb6011ee67582bb1bb789e3e191dcffeae2cb) Show the parent zone for shared landmark names in settings
- [fb9bd76f](https://github.com/lepola/northlight/commit/fb9bd76fb5e05939b1f6a8c79296580637f55925) Reject ambiguous appearance preset names
- [423a760c](https://github.com/lepola/northlight/commit/423a760c2885672d7d54d1e5cee2e1d4e0737e25) Apply a configured dungeon subzone before its parent appearance
- [38c08931](https://github.com/lepola/northlight/commit/38c0893166a4988b2d8fe72aef1d8fb2ac327a01) Expose inherited Tirisfal and Tanaris appearance controls
- [10382645](https://github.com/lepola/northlight/commit/10382645de5bb54f1a6179c50fccedc07c83e03f) Add opt-in shareable regional appearance presets
- [9aec035a](https://github.com/lepola/northlight/commit/9aec035a8c0235e1c4f90d1b02b8e5b73b934e3d) Add baked regional vibrance to the world composite
- [630f57db](https://github.com/lepola/northlight/commit/630f57dbd2f2c1ad304f6424b9331ee23af9d262) Edit regional daylight and night colour curves in game
- [580966ac](https://github.com/lepola/northlight/commit/580966acef7b52487e5a69b6d0fdb2936d6a05d9) Tune regional world tone curves for daylight and night
- [85c54eac](https://github.com/lepola/northlight/commit/85c54eac0e313d4a097bb180003fd86b035c85c0) Tune fog colour, shadow contrast and slime by region in the game menu
- [dfb9b19e](https://github.com/lepola/northlight/commit/dfb9b19e06b9ff084f75698534673e7dac391558) Refresh the bundled Tideglass core with regional slime settings and GPU savings
- [43519d32](https://github.com/lepola/northlight/commit/43519d32743168b175282553f1a9ccb3ec470c90) Turn off depth blur on the Performance water preset
- [55bb090a](https://github.com/lepola/northlight/commit/55bb090af41d3b7a233ae1e3311aaefa58f8ee39) Sample bloom from the completed Tideglass surface
- [5b08abe7](https://github.com/lepola/northlight/commit/5b08abe7993f30e11854e30caa09681ac997a7ae) Draw overhead lettering over the finished world with its native depth test
- [a6e28669](https://github.com/lepola/northlight/commit/a6e28669cbc5129f2537452ed9f80dba7d2ce790) Keep visible overhead names readable through native glow and world anti-aliasing
- [b090d651](https://github.com/lepola/northlight/commit/b090d651a05f68d51fac7cffcd14abe077ba507c) Use one foreground stencil decision for world and water
- [434f5ccd](https://github.com/lepola/northlight/commit/434f5ccd5fc2d82dffc79b0c894b3dc127997dbc) Protect visible floating names during Tideglass surface composition
- [f86906e8](https://github.com/lepola/northlight/commit/f86906e8bdca1c8e2a1683b53318336daa8c211d) Include nearby reflected scenery in the Ultra Water preset
- [db37e67c](https://github.com/lepola/northlight/commit/db37e67cefbcfad3785bf375ce691b983daa33cf) Sample native scenery poses only while Tideglass is acquiring a placement
- [02699cb9](https://github.com/lepola/northlight/commit/02699cb9501f54bec0d7d913b1da281850617a43) Supply nearby fixture lights to Tideglass fine water highlights
- [3345eebb](https://github.com/lepola/northlight/commit/3345eebb60a520c099d844c80d3ffe06ed5330a4) Show the remembered sky choice in the installer prompt
- [c78a0d1b](https://github.com/lepola/northlight/commit/c78a0d1b2bdc9cbd36e7b7f0b3181d5ea20a0966) Preserve unfamiliar Mulgore skies and finish the remaining art installation
- [eb44c661](https://github.com/lepola/northlight/commit/eb44c661832de8424a2f6a51a5d8bc6680b967a2) Offer fine water and slime highlights on the Ultra Water preset
- [687c49a1](https://github.com/lepola/northlight/commit/687c49a18f2cff72194db1e30c461a3052272223) Export the Tideglass core with optional fine water and slime highlights
- [9d6e4f14](https://github.com/lepola/northlight/commit/9d6e4f14244ee0ffa83ecd097038102e46c80dd6) Include Tideglass shore waves with continuous crest brightness
- [3507e394](https://github.com/lepola/northlight/commit/3507e3948575c5dc6d6880c45b8c3e1027a83738) Update Tideglass with filtered lava banks and repaired shallow-water edges
- [86ce7417](https://github.com/lepola/northlight/commit/86ce7417a07def91dffc7859025ac2cb71d4b564) Supply measured view fog to distant Tideglass reflections
- [3afcce70](https://github.com/lepola/northlight/commit/3afcce7099146fe12e12725dd22854ce30ca2328) Tell Tideglass when spatial fog lights the reflected world
- [44b0dbfd](https://github.com/lepola/northlight/commit/44b0dbfdd3cad2662b351f10597d5f724541158a) Include sheltered water glints and clearer submerged banks
- [f8c6b8e4](https://github.com/lepola/northlight/commit/f8c6b8e445999bf136d23aca340f5acb5908ce8d) Include Tideglass wet foam highlights
- [b1c461b4](https://github.com/lepola/northlight/commit/b1c461b472cff4f34fcc59e28042c306490686d5) Include Tideglass shallow-water lighting
- [5bf1baf8](https://github.com/lepola/northlight/commit/5bf1baf80d3c6fd261c39ab9e48add3f8221eae0) Include Tideglass sky lighting for underwater views
- [49eb11be](https://github.com/lepola/northlight/commit/49eb11bee00f0f7276d300dedf70980921456825) Include Tideglass lighting for enclosed slime pools
- [8f9e9284](https://github.com/lepola/northlight/commit/8f9e92845d09b61267b1b9199981bc951ea96eb4) Make the opposite Deeprun track visible through its glass
- [ebe57b6e](https://github.com/lepola/northlight/commit/ebe57b6ec3ecbf201335c77b78c55ea2007768e7) Include the verified Tideglass slime underside correction
- [85699422](https://github.com/lepola/northlight/commit/85699422fd6177231fa1ee30cce8ef059e7167d8) Include the verified Tideglass night elf sail correction
- [5efcf40d](https://github.com/lepola/northlight/commit/5efcf40da2c447a3816af39ac7bf268fa3ef5f5f) Keep Tideglass active across multisample graphics resets
- [077bf99b](https://github.com/lepola/northlight/commit/077bf99ba2d8b6a8e2a194063ad91b07a2b730e7) Offer Far reflections with a separate Ultra Water preset
- [ad18ccc1](https://github.com/lepola/northlight/commit/ad18ccc18e3c171bbdf141cca42584038188d7b5) Track the disposable Linux and Windows release rehearsal
- [50060a0c](https://github.com/lepola/northlight/commit/50060a0c734a7939ea7764981f3d0a015bec23fc) Retain concise test results and retire superseded capture comparisons
- [32400817](https://github.com/lepola/northlight/commit/324008178a8a8ffd09e5db9bbcc520b79a57ebc6) Isolate art-layer scratch files in shared test output
- [2ab911a8](https://github.com/lepola/northlight/commit/2ab911a8124fd319b6d6bf5874c028c444effc68) Discard generated art archives after their checks pass
- [c93e0eca](https://github.com/lepola/northlight/commit/c93e0eca9b411807b0b33c781bf3c73b9634c569) Select affected tests from a single-branch beta checkout
- [920a7602](https://github.com/lepola/northlight/commit/920a76028cb7162868ec7833427e85cd1aba4a39) Collect a problem report's logs into one ZIP from every package
- [b66e5cc3](https://github.com/lepola/northlight/commit/b66e5cc3fb001ae0df24b27f81f7a5c4540cccb0) Finish the water frame when no liquid was drawn, for the underwater view looking down
- [249ed907](https://github.com/lepola/northlight/commit/249ed907874bfffb3b76778f1dd5468d1e210820) Export Tideglass with the underwater view on frames without liquid
- [2ddb2d44](https://github.com/lepola/northlight/commit/2ddb2d44aad7e23e05511b80eee5edfbacaaab5e) Point the README at Northlight 0.3.217 + Tideglass 0.1.0, with an untested macOS download
- [352fcb8a](https://github.com/lepola/northlight/commit/352fcb8a5b8831e0ebbfcc7fece020ed35790a8c) Name combined packages by the Northlight and Tideglass versions they hold
- [d5e98760](https://github.com/lepola/northlight/commit/d5e98760a4f6284ef523be1a6e0d616cc66ea9a5) Renderer 0.3.217
- [1d3e7d98](https://github.com/lepola/northlight/commit/1d3e7d985d916efe07459baf182e265ea6272386) Export Tideglass 0.1.0
- [b3214a0e](https://github.com/lepola/northlight/commit/b3214a0e033ee88d5518db9d8b19087894b01a7f) Export the current Tideglass core
- [8205fa64](https://github.com/lepola/northlight/commit/8205fa64b0efd56f2b7c268c34790368f989da7e) Say that the game's code stays unchanged and how underwater looks without Tideglass
- [7a4b0fe8](https://github.com/lepola/northlight/commit/7a4b0fe80c3ce6a380521e5c78ffdd69c5386248) Export the Tideglass core without fog and wake writers
- [7f4f9d5b](https://github.com/lepola/northlight/commit/7f4f9d5b1a0ae19d7b221af5c731184a910df3fa) Export the Tideglass core that logs transports on the current map
- [3f175c23](https://github.com/lepola/northlight/commit/3f175c23b84ca415ee60bafe2f4d57bea3bd9a38) Refuse a Tideglass core that could change the client's code
- [ddbbdb5e](https://github.com/lepola/northlight/commit/ddbbdb5e1b3d5313a1aadd402e29a3f26c226ab2) Light underwater scenes as above water through the combo art layer
- [d851da8b](https://github.com/lepola/northlight/commit/d851da8b6f18b732ae50b6fa5bfd8f5c0c420d7b) Export the Tideglass core that never writes to the client
- [84260449](https://github.com/lepola/northlight/commit/84260449b041279e4ed622caac3eb0e60fa19807) Build the Northlight + Tideglass package for macOS as an untested preview
- [c0dad70a](https://github.com/lepola/northlight/commit/c0dad70a037a9bb4d57b625e139ce5c1dc2873fb) Run the combo installer tests for macOS and accept macOS ZIPs in the startup check
- [46fdc0af](https://github.com/lepola/northlight/commit/46fdc0af3f8ab4e4ca56341567c2ae43aaecfde0) Rewrap the combo package README and explain uninstall and the Windows fallback
- [d08af40f](https://github.com/lepola/northlight/commit/d08af40f47faf31e2a43952fb6affeee37997f13) Make the beta README and settings guide accurate and player-first
- [44ee0d4e](https://github.com/lepola/northlight/commit/44ee0d4e38feb07a57dd30f15e9bd2465d9db812) Link players directly to the first Tideglass beta downloads
- [a32237f1](https://github.com/lepola/northlight/commit/a32237f11ecc40a67f7ca4de4bf34bac7fab0bcb) Soften the transition from reflected scenery to sky
- [daa0267e](https://github.com/lepola/northlight/commit/daa0267e3bd52ca21ad6e9c2458df55351ff3a02) Extend the full-strength range of standard water reflections
- [785183a3](https://github.com/lepola/northlight/commit/785183a346dc5fe781c4af1f987f971d1f8a913e) Offer water performance presets with scalable scenery reflections
- [f148620c](https://github.com/lepola/northlight/commit/f148620c32598c2cdda3c649df7106f3b3e8f5ff) Add Tideglass controls to the in-game Northlight settings
- [77b24cef](https://github.com/lepola/northlight/commit/77b24cef9545418701ec277e3c0c34be14d0d479) Wake the watchdog fixture as soon as a test record is available
- [c32df766](https://github.com/lepola/northlight/commit/c32df7668061bc1e4d5b2ae5b17ca086c828edb4) Exercise current combo defaults, render passes and cache behavior in branch tests
- [f0e41c3a](https://github.com/lepola/northlight/commit/f0e41c3a12022ad8d2736b2cb1aacdb97ca2e1a9) Validate HD particle texture mip chains alongside the stock originals
- [518cb499](https://github.com/lepola/northlight/commit/518cb49982c74cf3f482506bf79c404709bba0bd) Quote map names in the raised fog diagnostic
- [e6a76c22](https://github.com/lepola/northlight/commit/e6a76c22b6c6dc67bf26a9d332c39277310bf85c) Show the five liquid scenes in the player README
- [48b055ea](https://github.com/lepola/northlight/commit/48b055ea3904c562c151266db1539a227b833ab8) Give combo players a short platform guide and clearer install prompts
- [805da9c9](https://github.com/lepola/northlight/commit/805da9c99b1c307a16d4b5a25f1f26116447bf4a) Install the reference lighting, raised fog and scenery repairs by default
- [e97cfb3f](https://github.com/lepola/northlight/commit/e97cfb3fa141c7cdf4440bc7d73895ff170a28a1) Apply the optional art-layer default at the installer entry point
- [db02efa5](https://github.com/lepola/northlight/commit/db02efa57cb7b0d212253a22cbd74737b00e7fd0) Exercise the packaged Tideglass startup and fallback paths under Wine
- [75bca5b5](https://github.com/lepola/northlight/commit/75bca5b5b8f01ce5b4005c5973d7d38eb8e899ca) Preserve weather and start with native water when the core is unavailable
- [8b2bec3b](https://github.com/lepola/northlight/commit/8b2bec3bf97c33060d60ff9ef8ff0609e64f7495) Package the combined renderer with reversible installation and portable client data
- [49b50980](https://github.com/lepola/northlight/commit/49b50980cb6dbb853bc534d0fe4fcded1b08baa4) Build the cooperative Tideglass core and Northlight host from reviewed branch sources
- [7b29b2ab](https://github.com/lepola/northlight/commit/7b29b2ab2f18daefbb94ef91fbf31ca4654fcf16) Document the Tideglass branch and verify modified client files survive installation

## Commits exclusive to lepola 0.3.189-pre1

- [b276a7eb](https://github.com/lepola/northlight/commit/b276a7ebb916c244854869537e8e73165d4a0210) Merge main into DXVK 3 branch; renderer version 0.3.189
- [571161a6](https://github.com/lepola/northlight/commit/571161a6c0e2ce7ca175933f734b8bd66659cd9f) Installer: one backend resolution, missing-only DXVK tolerance, safe marker paths
- [fbd7948e](https://github.com/lepola/northlight/commit/fbd7948e05ac6ae7522569b5dd672254b958812f) Proxy: DXVK 3 fallback by start marker only, bound to the DXVK build
- [6fb834c8](https://github.com/lepola/northlight/commit/6fb834c82cf38cfedf91dacd8922a88b8d1146ea) Docs: DXVK 3.1.1 default, dxvk2 fallback, driver and antivirus notes
- [b2e4d63f](https://github.com/lepola/northlight/commit/b2e4d63f3a771f320d62bd48f6c7a73be801e4d8) Installer: --backend dxvk2, keep the backend choice and the DXVK 3 marker
- [5a1f710f](https://github.com/lepola/northlight/commit/5a1f710f9d22fa25370e793f8501fe42bfe2aaa2) Package DXVK 3.1.1 as the default and DXVK 2.7.1 as dxvk2
- [de376ce2](https://github.com/lepola/northlight/commit/de376ce2d4429294dd7226d784ca2d686c458412) Proxy: DXVK 3.1.1 option name, dxvk2 backend and DXVK 3 start fallback (0.3.188)
