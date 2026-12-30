# Northlight 0.4.1 commit history

[Player changelog](../changelog.md#what-changed-since-0321817) · [0.4.1 release notes](release-0.4.1.md) · [Release revisions and upstream comparison](northlight-0.4.1-commit-index.md)

The December 30 build of [0.4.1](https://github.com/aphelion105/northlight/releases/tag/v0.4.1) contains **1,956 commits** since the fork's last shared revision with lepola. The daily tables list each commit once in UTC, including **1,692 individual changes** and **264 merges**. A merge can bring in changes already described on its source branch.

| Starting point | Commits through [`v0.4.1`](https://github.com/aphelion105/northlight/tree/v0.4.1) | Changes | Merges |
| --- | ---: | ---: | ---: |
| [Last shared revision](https://github.com/aphelion105/northlight/commit/e19ffee601acbad2b991917109bcb6d8b2f7d5ca) | 1,956 | 1,692 | 264 |
| [Previous release, 0.3.218.17](https://github.com/aphelion105/northlight/compare/v0.3.218.17...v0.4.1) | 1,104 | 932 | 172 |
| [December 25 snapshot](https://github.com/aphelion105/northlight/blob/2dd62d1dbf71d2d74fa49189300b58af6dd912ad/docs/release%20notes/northlight-0.4.1-commit-history.md) | 241 | 192 | 49 |

These ranges overlap. The December 25 snapshot ended at [`22a33717`](https://github.com/aphelion105/northlight/commit/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b) with 1,715 commits. Five more commits landed on [December 25](#2026-12-25) and 236 followed from [December 26](#2026-12-26) through [December 30](#2026-12-30).

Check the full history with `git rev-list --count e19ffee6..v0.4.1`. For the changes since the previous release, run `git log --reverse --format="%H %s" v0.3.218.17..v0.4.1`.

**[A]** Added · **[F]** Fixed · **[R]** Removed · **[C]** Changed

| Month | Days with commits | Commits | Merges included |
| --- | --- | ---: | ---: |
| [October](#october-2026) | [19](#2026-10-19) · [20](#2026-10-20) · [21](#2026-10-21) · [22](#2026-10-22) · [23](#2026-10-23) · [24](#2026-10-24) · [25](#2026-10-25) · [26](#2026-10-26) · [27](#2026-10-27) · [28](#2026-10-28) · [29](#2026-10-29) · [30](#2026-10-30) · [31](#2026-10-31) | 531 | 71 |
| [November](#november-2026) | [01](#2026-11-01) · [02](#2026-11-02) · [03](#2026-11-03) · [04](#2026-11-04) · [05](#2026-11-05) · [06](#2026-11-06) · [08](#2026-11-08) · [09](#2026-11-09) · [10](#2026-11-10) · [11](#2026-11-11) · [12](#2026-11-12) · [13](#2026-11-13) · [14](#2026-11-14) · [15](#2026-11-15) · [16](#2026-11-16) · [17](#2026-11-17) · [18](#2026-11-18) · [19](#2026-11-19) · [20](#2026-11-20) · [21](#2026-11-21) · [23](#2026-11-23) · [24](#2026-11-24) · [25](#2026-11-25) · [26](#2026-11-26) · [27](#2026-11-27) · [28](#2026-11-28) · [29](#2026-11-29) · [30](#2026-11-30) | 590 | 55 |
| [December](#december-2026) | [01](#2026-12-01) · [02](#2026-12-02) · [03](#2026-12-03) · [04](#2026-12-04) · [05](#2026-12-05) · [06](#2026-12-06) · [07](#2026-12-07) · [08](#2026-12-08) · [09](#2026-12-09) · [10](#2026-12-10) · [11](#2026-12-11) · [12](#2026-12-12) · [13](#2026-12-13) · [14](#2026-12-14) · [15](#2026-12-15) · [16](#2026-12-16) · [17](#2026-12-17) · [18](#2026-12-18) · [19](#2026-12-19) · [20](#2026-12-20) · [21](#2026-12-21) · [22](#2026-12-22) · [23](#2026-12-23) · [24](#2026-12-24) · [25](#2026-12-25) · [26](#2026-12-26) · [27](#2026-12-27) · [28](#2026-12-28) · [29](#2026-12-29) · [30](#2026-12-30) | 835 | 138 |
| **Total** | **71 days** | **1,956** | **264** |

## October 2026

### 2026-10-19

9 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Preserved translucent tree draws when rendering crossed a spell layer boundary. | [e2b8e219](https://github.com/aphelion105/northlight/commit/e2b8e2195587392d51d30e6aa9591304765d5f31) |
| [F] | Kept the original shader alpha masks when replaying tree shadows. | [48da8133](https://github.com/aphelion105/northlight/commit/48da8133adbd1214ea57ccdb3a7602eff191bf89) |
| [A] | Added alpha-tested grass shadows for terrain detail models. | [a29eb9dc](https://github.com/aphelion105/northlight/commit/a29eb9dc2608b5d9ff2eb7c6a5a97664794fa7ed) |
| [C] | Limited grass capture work on the CPU and audited depth-based shadow receivers. | [a273d278](https://github.com/aphelion105/northlight/commit/a273d278a7f745359831932c608f770154085320) |
| [A] | Made native grass shadow capture available as an optional quality setting. | [8bcff65d](https://github.com/aphelion105/northlight/commit/8bcff65dd793a57bb11d5c1a9d534623d6ec21af) |
| [C] | Documented the grass shadow option in the Windows settings table. | [6c691241](https://github.com/aphelion105/northlight/commit/6c6912419124cd5a73c1afae45adff0d855b3b97) |
| [F] | Kept the original distance fade when replaying grass shadows. | [3cf694f2](https://github.com/aphelion105/northlight/commit/3cf694f264d5b12c2b3220947a7ec9ca63f4f1c8) |
| [C] | Corrected the documented grass shadow default for the Quality preset. | [89d9d171](https://github.com/aphelion105/northlight/commit/89d9d171783ae8c50598232dcdd76e05a3427988) |
| [C] | **Merge** · Merged upstream main into the October 20 release preparation branch. | [afccb0b6](https://github.com/aphelion105/northlight/commit/afccb0b63502092654f3574e541850e4788ce987) |

### 2026-10-20

4 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [A] | Enabled newly introduced Quality effects once during normal upgrades. | [0264efc8](https://github.com/aphelion105/northlight/commit/0264efc8cdeeb595ae33dfcf19b71d1f2aaecf21) |
| [A] | Enabled new grass shadow defaults for existing Quality users. | [06348c4e](https://github.com/aphelion105/northlight/commit/06348c4e8f9e1988b3b9abb39ddea16abefe0bb4) |
| [C] | Kept migrated effect values controlled by the selected preset. | [c0dc0a56](https://github.com/aphelion105/northlight/commit/c0dc0a564291bc84874ae08876d279a69b115d02) |
| [C] | **Merge** · Merged current main while preserving alpha-aware foliage shadows. | [c61cc3b3](https://github.com/aphelion105/northlight/commit/c61cc3b34db6be8ba168f8e59b6955b0992e2a3e) |

### 2026-10-21

102 commits, including 23 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [A] | Added opt-in DXVK 3 engine-name workaround with pinned callback lifetime. | [4bf65fca](https://github.com/aphelion105/northlight/commit/4bf65fca899e5ee5818efe7c8f6a2f287580eea3) |
| [A] | Added shadows from selected local lights during the day and at night. | [7caa024e](https://github.com/aphelion105/northlight/commit/7caa024ee048716859c1536b8367213304aac745) |
| [A] | Added optional scRGB output with separate color handling for the game world and UI. | [e9318c03](https://github.com/aphelion105/northlight/commit/e9318c030c73e000f06bebf64781344b652f5d45) |
| [A] | Derived normal maps, parallax occlusion and cavity shading from existing materials. | [4a4a4cd3](https://github.com/aphelion105/northlight/commit/4a4a4cd32efd2b36311c99848627df7562b4f08c) |
| [C] | Preserved material cache working sets and avoided redundant POM state. | [d07b3789](https://github.com/aphelion105/northlight/commit/d07b37896883a4c450441869ad7806485ef3792e) |
| [A] | Added bounded UI atlas diagnostics and streamed upload provenance. | [11d03e50](https://github.com/aphelion105/northlight/commit/11d03e5092342edccf628b812fd43029de9da37b) |
| [C] | Returned success explicitly from the reusable GPU fixture. | [fa794c02](https://github.com/aphelion105/northlight/commit/fa794c029aaba750843cf2d4aef44dd550532b6a) |
| [C] | Extended material relief to signed height, bounded geometry and animated M2. | [018c64d0](https://github.com/aphelion105/northlight/commit/018c64d0d0765b854008835ffcd9fa5d99c9feb9) |
| [C] | Kept streamed HDR target rebinding on the logical-backbuffer path. | [0e4f5960](https://github.com/aphelion105/northlight/commit/0e4f5960c13afbc1f9e7eda79fd03d8690bcae06) |
| [C] | Assembled independent render feature PRs for combined testing. | [aa8e79a5](https://github.com/aphelion105/northlight/commit/aa8e79a525dd31014dbfe7ca613fd5315441d34b) |
| [C] | Made art layer, cache variant and client archive order tests portable across clients and consoles. | [3bff78f0](https://github.com/aphelion105/northlight/commit/3bff78f0eb2a86c5aab14215931d872829ff09b6) |
| [C] | Made art layer, cache variant and client archive order tests portable across clients and consoles. Same lines changed as in `3bff78f0`. | [be7d8b19](https://github.com/aphelion105/northlight/commit/be7d8b19e201a8f3d82fb381009ae075d89e696f) |
| [C] | Made art layer, cache variant and client archive order tests portable across clients and consoles. Same lines changed as in `3bff78f0`. | [a52e1b09](https://github.com/aphelion105/northlight/commit/a52e1b0988c0f49103f24398c721c57dc3321a73) |
| [C] | Made art layer, cache variant and client archive order tests portable across clients and consoles. Same lines changed as in `3bff78f0`. | [a46b4fa3](https://github.com/aphelion105/northlight/commit/a46b4fa3a453b8fcec5edc0a689d6b99a9f7ca2c) |
| [C] | Made art layer, cache variant and client archive order tests portable across clients and consoles. Same lines changed as in `3bff78f0`. | [dff3fc20](https://github.com/aphelion105/northlight/commit/dff3fc207abe2481183a4d3625fb65bab8594047) |
| [C] | Made art layer, cache variant and client archive order tests portable across clients and consoles. Same lines changed as in `3bff78f0`. | [4a950a97](https://github.com/aphelion105/northlight/commit/4a950a97bc020a4834ea88b6d9a1b14cd8c54fbc) |
| [C] | Made cache variant, client archive order and client identity tests portable across clients and consoles. | [ebe3cb5c](https://github.com/aphelion105/northlight/commit/ebe3cb5cb7a9389b0a079dd40d542960e7566a4a) |
| [C] | Aligned AO fold, colour tent 2d and diagnostics switch tests with the feature branch. | [3733985c](https://github.com/aphelion105/northlight/commit/3733985c873b83e4de2a975da6dbb398c0f581d9) |
| [C] | Aligned actor shadows wiring, AO fold and capture skip wiring tests with the feature branch. | [3a8b7143](https://github.com/aphelion105/northlight/commit/3a8b714349991875f47aeb75f24cd6619e26419b) |
| [C] | Aligned AO fog capture, AO fold and colour tent 2d tests with the feature branch. | [73925779](https://github.com/aphelion105/northlight/commit/73925779def12e550250c073ad664ac4890670c0) |
| [C] | Aligned AO fog capture, AO fold and colour tent 2d tests with the feature branch. | [5f6525a9](https://github.com/aphelion105/northlight/commit/5f6525a9894a212d5d4b94fb354355ab56cd9013) |
| [C] | Aligned AO fold, colour tent 2d and DLL comparison tests with the feature branch. | [4aa4fb26](https://github.com/aphelion105/northlight/commit/4aa4fb26bda25e5574019d8081351d01538a5a6e) |
| [C] | Preserved material texture revisions and validated integrated contracts. | [53b37d82](https://github.com/aphelion105/northlight/commit/53b37d82a11e063e8a0e432f400c0fe7a358810d) |
| [C] | Preserved material texture revisions and validated integrated contracts. | [4c798552](https://github.com/aphelion105/northlight/commit/4c798552aed00e5598a21ceff7d80250b3a847a0) |
| [C] | **Merge** · Merged a994e194 into DXVK engine name (test resource declarations and portable native fixtures). | [779ad593](https://github.com/aphelion105/northlight/commit/779ad59356811a229557c55e3c9b4cb5396eb345) |
| [C] | **Merge** · Merged a994e194 into local source shadows (test resource declarations and portable native fixtures). | [74b434db](https://github.com/aphelion105/northlight/commit/74b434db1f5b2c4eab054085353c1df102512d40) |
| [C] | **Merge** · Merged a994e194 into automatic materials (test resource declarations and portable native fixtures). | [2c5de0bb](https://github.com/aphelion105/northlight/commit/2c5de0bb083c45cf5d94f5e4857e909d51f5bad3) |
| [C] | **Merge** · Merged a994e194 into experimental HDR (test resource declarations and portable native fixtures). | [2f501118](https://github.com/aphelion105/northlight/commit/2f5011182932e2a515a89e845281ef2ddfd61daa) |
| [C] | **Merge** · Merged a994e194 into UI atlas diagnostics (test resource declarations and portable native fixtures). | [6dbb40df](https://github.com/aphelion105/northlight/commit/6dbb40df07e8013b74d9c1a6d1e281426e833ae9) |
| [C] | **Merge** · Merged a994e194 into material displacement (test resource declarations and portable native fixtures). | [8ec7d2f5](https://github.com/aphelion105/northlight/commit/8ec7d2f5aabe9fb111d8701fe1bb49edfb3e430d) |
| [C] | **Merge** · Merged a994e194 into combined integration (test resource declarations and portable native fixtures). | [306fed9c](https://github.com/aphelion105/northlight/commit/306fed9cee73fdcde67514c0de7629e839f25cdf) |
| [C] | Adjusted native regression tests for lamp daylight, point light shadow and point shadow schedule. | [ec70eec4](https://github.com/aphelion105/northlight/commit/ec70eec4da3772e9c9612add926a79ad967f6dde) |
| [C] | Adjusted native regression tests for command stream scenarios, command stream wiring and legacy fog hold. | [d43f927a](https://github.com/aphelion105/northlight/commit/d43f927aa14848c2c604aae3fc44b623944fbe32) |
| [C] | Adjusted native regression tests for horizon haze, legacy fog hold and name mask. | [75f31997](https://github.com/aphelion105/northlight/commit/75f319975780f04b42be69c85c086bba0dad5cb8) |
| [C] | Adjusted native regression tests for horizon haze, legacy fog hold and name mask. Same lines changed as in `75f31997`. | [ba0c6145](https://github.com/aphelion105/northlight/commit/ba0c61457c6838ccfd01a72815b1f804182f9cd1) |
| [C] | Adjusted native regression tests for command stream scenarios, celestial veil and command stream wiring. | [ad6c9f8e](https://github.com/aphelion105/northlight/commit/ad6c9f8e54c6f8b81f671f59dad5e8ba309a7b55) |
| [C] | **Merge** · Merged d3933dcd into DXVK engine name (regression checks for optional renderer features). | [4303a051](https://github.com/aphelion105/northlight/commit/4303a051c7a740b531ace494e066a253965f1585) |
| [C] | **Merge** · Merged d3933dcd into local source shadows (regression checks for optional renderer features). | [92a5328e](https://github.com/aphelion105/northlight/commit/92a5328e7cbb94d78b97a9ee1dd7b5d9eb87292c) |
| [C] | **Merge** · Merged d3933dcd into material displacement (regression checks for optional renderer features). | [67e5a920](https://github.com/aphelion105/northlight/commit/67e5a92053fb07e6d925b4b9b7f95947f412d317) |
| [C] | **Merge** · Merged d3933dcd into automatic materials (regression checks for optional renderer features). | [9e7ef85c](https://github.com/aphelion105/northlight/commit/9e7ef85c7a98df9048d1ed6d647d0c306c694868) |
| [C] | **Merge** · Merged d3933dcd into experimental HDR (regression checks for optional renderer features). | [c334ee7c](https://github.com/aphelion105/northlight/commit/c334ee7c02103200aadd125c77c516da4020a57b) |
| [C] | **Merge** · Merged d3933dcd into UI atlas diagnostics (regression checks for optional renderer features). | [aa7db065](https://github.com/aphelion105/northlight/commit/aa7db06516a1a13b2112f6c8082c96a7d23d5b00) |
| [C] | **Merge** · Merged d3933dcd into combined integration (regression checks for optional renderer features). | [5866de7a](https://github.com/aphelion105/northlight/commit/5866de7a7e05d56f7351ac556069be0ba81abf43) |
| [C] | Adjusted native regression tests for command stream scenarios, translucent actor depth and vertex shader cache. | [a337223d](https://github.com/aphelion105/northlight/commit/a337223dcbf97482ebd1bfc0ece6745b0249a676) |
| [C] | Adjusted native regression tests for command stream scenarios, translucent actor depth and vertex shader cache. Same lines changed as in `a337223d`. | [5868bff5](https://github.com/aphelion105/northlight/commit/5868bff57ddea4cedac5f748acc361ab938a8025) |
| [C] | Adjusted native regression tests for command stream scenarios, translucent actor depth and vertex shader cache. Same lines changed as in `a337223d`. | [07f8dc24](https://github.com/aphelion105/northlight/commit/07f8dc2469592829c409aa032e5f96a09af02189) |
| [C] | Adjusted native regression tests for command stream scenarios, translucent actor depth and vertex shader cache. Same lines changed as in `a337223d`. | [d2b2fb23](https://github.com/aphelion105/northlight/commit/d2b2fb23baf489073fadf00beacfbce46aa2009c) |
| [C] | Adjusted native regression tests for command stream scenarios, translucent actor depth and vertex shader cache. Same lines changed as in `a337223d`. | [dfce7a35](https://github.com/aphelion105/northlight/commit/dfce7a3528b826a1c57988a0380e49d3ed2009ce) |
| [C] | Adjusted native regression tests for command stream scenarios, translucent actor depth and vertex shader cache. Same lines changed as in `a337223d`. | [50caa00c](https://github.com/aphelion105/northlight/commit/50caa00cd8e8a8da77ec659c659dd2bb253d5cc4) |
| [C] | Updated the PR testing guide and regression checks for draw ordering, actor depth and shader caching. | [b6e55f4b](https://github.com/aphelion105/northlight/commit/b6e55f4b1178bc37be9ad277604d0ed5eed38202) |
| [C] | **Merge** · Merged b7258ccf into DXVK engine name (deterministic timing and method tests). | [502223b4](https://github.com/aphelion105/northlight/commit/502223b44c7d7efd8079397fbe9976e0b6a0a389) |
| [C] | **Merge** · Merged b7258ccf into combined integration (deterministic timing and method tests). | [b6ca256b](https://github.com/aphelion105/northlight/commit/b6ca256b9c97ea414ad094060dc8fb32b193149e) |
| [C] | **Merge** · Merged b7258ccf into material displacement (deterministic timing and method tests). | [75135cd3](https://github.com/aphelion105/northlight/commit/75135cd30474abc505be8a61f5eafd7242970657) |
| [C] | **Merge** · Merged b7258ccf into automatic materials (deterministic timing and method tests). | [03aeb17b](https://github.com/aphelion105/northlight/commit/03aeb17b44750e0ce8edae015e731073f6ad22cc) |
| [C] | **Merge** · Merged b7258ccf into experimental HDR (deterministic timing and method tests). | [ff2f8629](https://github.com/aphelion105/northlight/commit/ff2f862995051198df64c847bd48eb8fcf9a9f91) |
| [C] | **Merge** · Merged b7258ccf into UI atlas diagnostics (deterministic timing and method tests). | [70487865](https://github.com/aphelion105/northlight/commit/7048786511204accf9ab79aab91a2b7139aac837) |
| [C] | **Merge** · Merged b7258ccf into local source shadows (deterministic timing and method tests). | [179e8a85](https://github.com/aphelion105/northlight/commit/179e8a85a0c7e9c5b1b3a21b4a76e52aa5d06089) |
| [C] | Normalized integration fixture text. | [e4a8d3c7](https://github.com/aphelion105/northlight/commit/e4a8d3c76c26b3e88ddbef2f5e804500869b5c77) |
| [C] | Covered the additional material memory-admission gate. | [42ba574f](https://github.com/aphelion105/northlight/commit/42ba574f4e260f1ec931ad16ea8ac388d57c4124) |
| [C] | Documented external HDR tuning and UI insertion requirements. | [0d7fe46c](https://github.com/aphelion105/northlight/commit/0d7fe46c5a67d0a49eec427aef811465a3aa5230) |
| [C] | Documented external HDR tuning and UI insertion requirements. Same lines changed as in `0d7fe46c`. | [ee64d0bb](https://github.com/aphelion105/northlight/commit/ee64d0bba367b862fb4090067f57f7c82b54959f) |
| [C] | Kept HDR review follow-up limited to the current implementation. | [ac08ee12](https://github.com/aphelion105/northlight/commit/ac08ee12fa3c11e1a06697de90543909508f84df) |
| [C] | Kept HDR review follow-up limited to the current implementation. Same lines changed as in `ac08ee12`. | [243b7d8d](https://github.com/aphelion105/northlight/commit/243b7d8ded86821be4ea4b2f4fbd90eef3faa452) |
| [C] | Preserved HDR multisampling across capture and Reset. | [e7e916fa](https://github.com/aphelion105/northlight/commit/e7e916fa4f9e208d97b8340e036a4ef7e1792b86) |
| [C] | Bounded static material caches and reused exact shadow and lookup work. | [f0d0957c](https://github.com/aphelion105/northlight/commit/f0d0957c78862feae197e42af590deabae0d9994) |
| [C] | Improved material displacement reuse, MSAA and pressure recovery. | [4e200832](https://github.com/aphelion105/northlight/commit/4e200832318a666f5e101fee60b9bbf2d7ac0042) |
| [C] | Improved material displacement reuse, MSAA and pressure recovery. | [5df0bc11](https://github.com/aphelion105/northlight/commit/5df0bc118d7ce337e10925172ae12b8130b123a1) |
| [C] | Integrated latest renderer fixes and measured material optimizations. | [3137bb4b](https://github.com/aphelion105/northlight/commit/3137bb4ba40b6136e595436c8ef88e6e44d7c4d7) |
| [C] | Reused POM height taps only at identical sample coordinates. | [e79c874e](https://github.com/aphelion105/northlight/commit/e79c874e1cdf822d76a5f6ef7de54442cdd0b877) |
| [C] | Integrated guarded POM and exact displacement work reuse. | [c22af653](https://github.com/aphelion105/northlight/commit/c22af653de327bbe35672995d60ef8a401782616) |
| [C] | Reused displacement preparation and exact compact index storage. | [7dfc4f12](https://github.com/aphelion105/northlight/commit/7dfc4f12362f5cd20888942ea64eac74376bec1c) |
| [C] | Integrated certified material state reuse and mirror safety. | [22b68066](https://github.com/aphelion105/northlight/commit/22b680665c390d876c36f9b5c07dda36b9bc1488) |
| [C] | Reused certified skinned constants and displacement declarations. | [d7d74af1](https://github.com/aphelion105/northlight/commit/d7d74af1414c3f6fde4b972ed5357f22f0f11314) |
| [C] | Indexed displacement candidates and counted each retained source only once. | [7a9f6523](https://github.com/aphelion105/northlight/commit/7a9f652341b76665bd8f6724c4156d87bff1dac0) |
| [C] | Indexed displacement candidates and counted each retained source only once. Same lines changed as in `7a9f6523`. | [6bea5926](https://github.com/aphelion105/northlight/commit/6bea59266afcf9a20768ab4c93ac2b33bfb4d3ec) |
| [C] | Indexed exact material variants after shared-source shortlisting. | [7649145f](https://github.com/aphelion105/northlight/commit/7649145f472b344f1356a542e0aa9e77e3952600) |
| [C] | Indexed exact material variants after shared-source shortlisting. Same lines changed as in `7649145f`. | [5d5da14c](https://github.com/aphelion105/northlight/commit/5d5da14ce3826df283dffde1366f82ab4e9275d5) |
| [C] | Preserved insertion order in equivalent-source lookup. | [958956ed](https://github.com/aphelion105/northlight/commit/958956edb9637816422d87e4bb9ea0bae68f3c4e) |
| [C] | Preserved insertion order in equivalent-source lookup. Same lines changed as in `958956ed`. | [50d270d3](https://github.com/aphelion105/northlight/commit/50d270d37564398fa5ff48853622aa02ecf804ac) |
| [C] | Bounded source hashing to words and reused retained fingerprints. | [49323c99](https://github.com/aphelion105/northlight/commit/49323c99ba0a1e49df676e6047149b1f89bbe82d) |
| [C] | Bounded source hashing to words and reused retained fingerprints. Same lines changed as in `49323c99`. | [09dbe009](https://github.com/aphelion105/northlight/commit/09dbe0096862618ec748d451fc872fad77b23440) |
| [C] | Documented displacement cache ownership and snapshot diagnostics. | [6e8baa6c](https://github.com/aphelion105/northlight/commit/6e8baa6c9059a4fce08e5488a629c5529b37a64a) |
| [C] | Documented displacement cache ownership and snapshot diagnostics. Same lines changed as in `6e8baa6c`. | [8ddd762a](https://github.com/aphelion105/northlight/commit/8ddd762a06c62bd93993799b67313d7e1016a4ff) |
| [C] | Updated private water-mask test API for ProcessVertices. | [1452daa9](https://github.com/aphelion105/northlight/commit/1452daa9a0393459e2bbe2e11a807a6b19a8bc60) |
| [C] | Updated private water-mask test API for ProcessVertices. Same lines changed as in `1452daa9`. | [6ee6f760](https://github.com/aphelion105/northlight/commit/6ee6f7609403d30ca78e3baf2d74a4c5c5c74dad) |
| [C] | Kept HDR UI boundaries stable and deferred optional targets. | [005588c3](https://github.com/aphelion105/northlight/commit/005588c3d93403363f86dcfb61b035f4d2152b8d) |
| [C] | Updated material pressure and draw-gate test adapters. | [ea721424](https://github.com/aphelion105/northlight/commit/ea721424eefbfa6224f566d180821f0dd626841d) |
| [C] | Integrated HDR boundary and lazy resource fixes. | [21dd9940](https://github.com/aphelion105/northlight/commit/21dd9940049804d4f3e3e2b7d5ae2d7df7f426e9) |
| [C] | Kept inspected window messages wakeable during replay waits. | [55cd483d](https://github.com/aphelion105/northlight/commit/55cd483dc0d892505659c4d6d260ad4f8392ff6f) |
| [C] | Kept inspected window messages wakeable during replay waits. Same lines changed as in `55cd483d`. | [490ff019](https://github.com/aphelion105/northlight/commit/490ff0190fd46eaf455761802c100101e87741cc) |
| [C] | Skipped unused CPU height profiles for model normal builds. | [60d41da2](https://github.com/aphelion105/northlight/commit/60d41da2b06099220608c21d9c09b9cfc49a0317) |
| [C] | Skipped unused CPU height profiles for model normal builds. Same lines changed as in `60d41da2`. | [3f8455fe](https://github.com/aphelion105/northlight/commit/3f8455fe274cd15748d2fa7ae8b8b44afc9dec10) |
| [C] | **Merge** · Merged latest main while retaining rendering fixes and material extensions. | [4181708c](https://github.com/aphelion105/northlight/commit/4181708c2d819a01992b4ad71fcadc41833bd6fa) |
| [C] | Kept celestial glow stable through sky-only frames and transient reads. | [c7b203a8](https://github.com/aphelion105/northlight/commit/c7b203a8b1a14d8e6f45f24d719000f1fca6aedf) |
| [C] | Reused material replay shader bindings and batched POM constants. | [264cd210](https://github.com/aphelion105/northlight/commit/264cd2109ed583a6cbc790954547096c6f7b4a9f) |
| [C] | Recycled unleased normal-map targets under cache pressure. | [b846af87](https://github.com/aphelion105/northlight/commit/b846af872a4a5300ed081d56ebcda8398eee2865) |
| [C] | **Merge** · Merged latest main and preserved material rendering interfaces. | [10709ba0](https://github.com/aphelion105/northlight/commit/10709ba0e6ae268c14ec2669b5dc545c87883d62) |
| [C] | Reused material replay shader bindings and batched POM constants. Same lines changed as in `264cd210`. | [749a609d](https://github.com/aphelion105/northlight/commit/749a609db3e6f97af56edea512604f8aa6d83105) |
| [C] | Recycled unleased normal-map targets under cache pressure. Same lines changed as in `b846af87`. | [03a2735c](https://github.com/aphelion105/northlight/commit/03a2735c2b444de2dc741414e1eaf613ad637a62) |
| [C] | Preserved material shading and shadow identities in wide lamp batches. | [2ff23af1](https://github.com/aphelion105/northlight/commit/2ff23af1a83c275efaf514a3579f0af65a7cce7b) |
| [C] | Validated merged lamp shaders and appended quality settings. | [43090eaf](https://github.com/aphelion105/northlight/commit/43090eaf99db1c788a158e17cdc38b08f3d16e70) |
| [C] | Kept the next settings draft editable while Apply saves. | [283388b2](https://github.com/aphelion105/northlight/commit/283388b22233f9a3fd7c04b171264fd7adea852f) |

### 2026-10-22

20 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reduced main-thread EVENT query spinning adaptively. | [4b6d5fc3](https://github.com/aphelion105/northlight/commit/4b6d5fc3ab693b6662ec14b827b998c14f7e486d) |
| [C] | Offloaded displacement height and bounded material preparation. | [56f6cda4](https://github.com/aphelion105/northlight/commit/56f6cda401db8e62912e7fe4176c807c92eaba08) |
| [C] | Verified range snapshots across independent stream writes. | [162c261a](https://github.com/aphelion105/northlight/commit/162c261ab85861c06c21ecc28e5f0e0162531b39) |
| [C] | Admitted distant displacement before material capture setup. | [44b3c682](https://github.com/aphelion105/northlight/commit/44b3c6823e4c7b8b812c491abe7e6ffc166d0b0f) |
| [C] | Bounded rejected material work and validated experimental shared POM. | [f8a9a65f](https://github.com/aphelion105/northlight/commit/f8a9a65f855195154b02e0a40e4179b85b3c66ea) |
| [C] | Retained bounds metadata and matched capture range to effects. | [1f98a0b6](https://github.com/aphelion105/northlight/commit/1f98a0b6df194d570cd4fd70b4230f602eb9be79) |
| [C] | Profiled material stages and restricted near occlusion work. | [7c5c6995](https://github.com/aphelion105/northlight/commit/7c5c69950fdd863c5c7fdb963777a52981900f76) |
| [C] | Batched MSAA M2 material captures and exposed visibility loss. | [fb3ed481](https://github.com/aphelion105/northlight/commit/fb3ed48149c0a4a9917925d36b0164f68648ad47) |
| [C] | Batched opaque world captures and restored native material coverage. | [6db9341c](https://github.com/aphelion105/northlight/commit/6db9341ce8f4bec3b6c01e5fdd196a1ec92ca109) |
| [C] | Batched guarded M2 alpha captures and retained warm source snapshots. | [110a1e38](https://github.com/aphelion105/northlight/commit/110a1e38e2f2e19cde905fde2e138aac9fd17d3e) |
| [C] | Kept immutable material capture geometry resident on GPU. | [ba4a7554](https://github.com/aphelion105/northlight/commit/ba4a7554ef840b32d13ad5c6f24637a5bdcfaf3d) |
| [C] | Shared tracked material source snapshots across geometry passes. | [840faf8f](https://github.com/aphelion105/northlight/commit/840faf8f400362a007e7caa971051d6086683034) |
| [C] | Reused unchanged material capture states within each flush. | [ddff7cf8](https://github.com/aphelion105/northlight/commit/ddff7cf8498b4fda64e400cf2ee454d50a9dd585) |
| [C] | Reduced redundant fog, AO and static scene work. | [0be2a10b](https://github.com/aphelion105/northlight/commit/0be2a10b672b4542b1083dd779e3cd5023669cd6) |
| [C] | Reduced camera-turn bounds and terrain cache churn. | [c5ef83c3](https://github.com/aphelion105/northlight/commit/c5ef83c3d218c72af1d799f14a4dc554234b7f7e) |
| [C] | Reduced terrain GPU upload churn and profiled rotation stalls. | [bc382d99](https://github.com/aphelion105/northlight/commit/bc382d99257fc5054c1d1fb151063e36b4d8bfb7) |
| [C] | Avoided inactive material shader builds and duplicate terrain indices. | [11f79a89](https://github.com/aphelion105/northlight/commit/11f79a89aff70844a3211470b9d1dfca96dddbdf) |
| [C] | Shared exact terrain source indices to reduce rotation cache churn. | [14045916](https://github.com/aphelion105/northlight/commit/1404591678bee9f2d265efed1b7cf1c6966bce46) |
| [C] | Retained terrain snapshots and specialized exact actor pose evaluation. | [31d20e18](https://github.com/aphelion105/northlight/commit/31d20e182fd9f4a849df90aed85e773e3800a8d0) |
| [R] | Withdrew water SSR and narrowed shared GI invalidation. | [ac966cef](https://github.com/aphelion105/northlight/commit/ac966cef51d1ce45c102e1f5787aada8a05a8832) |

### 2026-10-23

65 commits, including 32 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Shared scene acceleration, shadow preparation and capture source lifetimes. | [cc69996b](https://github.com/aphelion105/northlight/commit/cc69996b131b05c9ea25e00c98aca83c50ed080c) |
| [C] | Reused validated terrain capture inputs and compact exact cache keys. | [b76728c3](https://github.com/aphelion105/northlight/commit/b76728c383d154af71e04a9afedec47ed81cc68a) |
| [C] | Reused exact scene geometry and bounded shadow preparation. | [94a8b3e7](https://github.com/aphelion105/northlight/commit/94a8b3e7579182bd94c66e81cd0cf8c69c7c5639) |
| [C] | Preserved resident replay geometry under cache count pressure. | [17364a8b](https://github.com/aphelion105/northlight/commit/17364a8b972e6360d6f5e48de915469855657a28) |
| [C] | Matched local light batching costs to compiled shader instructions. | [98f9cde0](https://github.com/aphelion105/northlight/commit/98f9cde0dd3fab2734f12641250d27f0b57edc74) |
| [F] | Restored complete test discovery and validated rotation optimization evidence. | [3dfdb387](https://github.com/aphelion105/northlight/commit/3dfdb3873a0f1c686cfef37e6aaebbf5b573af6d) |
| [C] | **Merge** · Merged upstream main while preserving integrated rendering contracts. | [dc79563e](https://github.com/aphelion105/northlight/commit/dc79563e81cf93d4f667921b7cbfc3181b335cb3) |
| [C] | **Merge** · Merged upstream main while preserving material capture contracts. | [22b2856c](https://github.com/aphelion105/northlight/commit/22b2856c518e6083013f90b6392fbb59568e2cb9) |
| [C] | **Merge** · Merged latest main and retained optional DXVK callback lifetime safeguards. | [620de5b9](https://github.com/aphelion105/northlight/commit/620de5b9d419f367489ae631b2c945f6367e283d) |
| [C] | Exercised the real job system TSan configuration and recorded the premerge gate. | [da0ffe59](https://github.com/aphelion105/northlight/commit/da0ffe592bb1e3dd86e7d3f61a37ddb6295475a9) |
| [C] | **Merge** · Merged automatic material history and retained static MSAA regression. | [5a1e2e55](https://github.com/aphelion105/northlight/commit/5a1e2e5538b56b11538985675326760229194f45) |
| [C] | **Merge** · Reconciled adaptive EVENT wait history with integrated query profiling. | [738fc6ad](https://github.com/aphelion105/northlight/commit/738fc6ad1da599d7e8330c7166d2cd7c4540eb01) |
| [C] | **Merge** · Merged current upstream while preserving HDR and particle replay contracts. | [f75c394d](https://github.com/aphelion105/northlight/commit/f75c394d748a84997abb356e8dec6dcabbe0811b) |
| [C] | **Merge** · Merged upstream and preserved exact failed atlas upload diagnostics. | [8903522c](https://github.com/aphelion105/northlight/commit/8903522c4179fbbf90ff3d4f1d85a637aea60e82) |
| [C] | Kept deferred-log audit aligned with upstream frame counters. | [b7b5593f](https://github.com/aphelion105/northlight/commit/b7b5593fab1229baed67316ac0e9c4dd7497ec73) |
| [C] | Kept explicit MSAA validation outside the default test registry. | [c8eaa9c9](https://github.com/aphelion105/northlight/commit/c8eaa9c90902258ec52db1b9ef077fb140a15b97) |
| [C] | **Merge** · Reconciled material and displacement histories while retaining shared capture optimizations. | [73ae256a](https://github.com/aphelion105/northlight/commit/73ae256adb879dc8f7a757a908d34fc1b87bb7df) |
| [C] | **Merge** · Kept explicit material MSAA validation outside default test discovery. | [b8a89aa7](https://github.com/aphelion105/northlight/commit/b8a89aa7a532bb6600a698036154a0b5b00686d7) |
| [C] | Kept deferred-log ordering checks valid with equipment frame bookkeeping. | [ec0e26c0](https://github.com/aphelion105/northlight/commit/ec0e26c085c119df56e8a09935551257fb6ec4a6) |
| [C] | Kept deferred-log ordering checks valid with equipment frame bookkeeping. Same lines changed as in `ec0e26c0`. | [4897edf2](https://github.com/aphelion105/northlight/commit/4897edf2868386a6570b8fedc838f03771bc6ea3) |
| [C] | **Merge** · Reconciled render context history and retained explicit art-layer skip reasons. | [4c3814c3](https://github.com/aphelion105/northlight/commit/4c3814c314beeb5159fdb51bd1804da7412d3f49) |
| [C] | **Merge** · Reconciled DXVK compatibility history and preserved integrated validation coverage. | [e6cec60a](https://github.com/aphelion105/northlight/commit/e6cec60a87d6dcafdb67c1fc62762158b4296755) |
| [C] | **Merge** · Reconciled selectable AO history and preserved integrated HDR and blur guards. | [21111642](https://github.com/aphelion105/northlight/commit/21111642a3e71abab7f4b324621066e34e5b18c4) |
| [C] | **Merge** · Reconciled celestial history without reverting optimized fog or material shaders. | [7e08486d](https://github.com/aphelion105/northlight/commit/7e08486df0f6dce944fc22dc693d7f55a82d20d5) |
| [C] | **Merge** · Reconciled HDR history and preserved the extended AO and HDR lifetime oracle. | [43fae6a9](https://github.com/aphelion105/northlight/commit/43fae6a954a6dd22d4c5240082498b4afb2717d6) |
| [C] | **Merge** · Reconciled atlas diagnostics history and reported null-destination upload failures accurately. | [9c855ebe](https://github.com/aphelion105/northlight/commit/9c855ebe6eb0104fbba466e143003be50913ea7f) |
| [C] | **Merge** · Reconciled settings history while preserving native material and AO controls. | [baa49a84](https://github.com/aphelion105/northlight/commit/baa49a84847ecad7d26f71a8a79cfe1348d4c875) |
| [C] | **Merge** · Preserved exact deferred-diagnostics ordering in the integrated frame audit. | [d24f845f](https://github.com/aphelion105/northlight/commit/d24f845f28339c629a26c903bf321db27006c0ee) |
| [C] | **Merge** · Reconciled celestial validation with the retained draw-policy oracle. | [02c7779d](https://github.com/aphelion105/northlight/commit/02c7779ded3139448b49753ea3443b39fddec057) |
| [C] | **Merge** · Merged upstream lamps and particles while preserving automatic materials. | [88fbcf2f](https://github.com/aphelion105/northlight/commit/88fbcf2fbf8cf7a9d401fa7d887bb3a867c98cac) |
| [C] | **Merge** · Merged upstream light selection while preserving bounded source shadows. | [2f6296c4](https://github.com/aphelion105/northlight/commit/2f6296c4a7cbddd8c50e81fe2d3a7c6e2cc818a0) |
| [C] | **Merge** · Reconciled local-shadow history with material-aware lighting and preserved lamp limits. | [d295c6b7](https://github.com/aphelion105/northlight/commit/d295c6b77adf8f2cea797fb5188b48d3a67dc1ea) |
| [C] | **Merge** · Reconciled focused settings changes that avoid redundant GI invalidation. | [f3a5c0b1](https://github.com/aphelion105/northlight/commit/f3a5c0b1c9c71c038a002f82131c46f5bb48cb6c) |
| [C] | Kept the renderer census comment in ASCII. | [0a58972f](https://github.com/aphelion105/northlight/commit/0a58972f60d23cca72daa39f37d0eb44ff992c79) |
| [C] | Aligned source-shadow fixtures with upstream lamp policy and preserved UTF-8. | [b609bafc](https://github.com/aphelion105/northlight/commit/b609bafc909d433e18702444f78f0b88a348ed3a) |
| [C] | **Merge** · Merged upstream lighting while preserving alpha-aware vegetation shadows. | [e5facf72](https://github.com/aphelion105/northlight/commit/e5facf727640d10ad554019e3d5fc9a37bbe0e3c) |
| [C] | Indexed generated normal maps with exact cache lifecycle coverage. | [5b85fc60](https://github.com/aphelion105/northlight/commit/5b85fc601f905098a5e6754c039c55080bdd90ae) |
| [C] | **Merge** · Preserved the upstream-refreshed automatic material history. | [48784952](https://github.com/aphelion105/northlight/commit/487849528d66fb36b2e65df40169d6bf7f3e41d5) |
| [C] | **Merge** · Reconciled local-shadow validation and UTF-8 documentation repairs. | [2b461bcb](https://github.com/aphelion105/northlight/commit/2b461bcbd19cc8f471173e77d1e803e7fcee82e2) |
| [C] | **Merge** · Reconciled vegetation history without changing validated integrated rendering. | [0a341f7c](https://github.com/aphelion105/northlight/commit/0a341f7cade9dd228d875b5f2183901a972d55a0) |
| [C] | **Merge** · Consolidated material history and added exact normal-cache index regression coverage. | [ddd72e5c](https://github.com/aphelion105/northlight/commit/ddd72e5cead722a531a9a79b6f9937694de8a4bf) |
| [R] | Removed duplicate normal-cache helper introduced by history reconciliation. | [533f9267](https://github.com/aphelion105/northlight/commit/533f9267f11f4c3a52b263d2b6e56f46305f7079) |
| [C] | **Merge** · Consolidated performance and adaptive-wait history with validated integrated shaders. | [e13d709a](https://github.com/aphelion105/northlight/commit/e13d709a9b7a96348d20c6b5074abe443d1fbd2c) |
| [C] | Documented reviewed PR consolidation and preservation evidence before the final gate. | [173d9756](https://github.com/aphelion105/northlight/commit/173d97564ff33809ba639a6ecf93da3fd42fe9a4) |
| [C] | **Merge** · Preserved performance fixture cleanup in consolidated history. | [8ebc0677](https://github.com/aphelion105/northlight/commit/8ebc06773e8078d3572403de6cbb1abc28ca8d5c) |
| [C] | Preserved reviewed source shadow policies in expanded emitter catalog. | [e90f4dc9](https://github.com/aphelion105/northlight/commit/e90f4dc9adab2c74867d258780eba3a2b1e9f747) |
| [C] | **Merge** · Preserved reconciled local-source shadow policy in the integration history. | [79dd6da7](https://github.com/aphelion105/northlight/commit/79dd6da74361f1dd2fc93f2749f4de760de9c001) |
| [C] | Documented final optimization, integration and validation results. | [9543935d](https://github.com/aphelion105/northlight/commit/9543935de2a8f4949073d756d5859f9d11b6679a) |
| [C] | Validated personal profiles independently from factory defaults. | [af397334](https://github.com/aphelion105/northlight/commit/af3973347ab140792925bd0285db07de01c76bde) |
| [F] | Restored reproducible StormLib source with unchanged binary pins. | [fd6b3a4b](https://github.com/aphelion105/northlight/commit/fd6b3a4bb7853f36abfd299079b34e37d12c7fad) |
| [C] | Preserved terrain retention during demand-only memory pressure. | [ae6a879e](https://github.com/aphelion105/northlight/commit/ae6a879ecadbf1c87948398c1d5d57e6b1f55704) |
| [C] | Recorded verified MPQ rotation delivery and artifact identity. | [de0d60f8](https://github.com/aphelion105/northlight/commit/de0d60f881ceae554ab319ce84275063c844f6df) |
| [C] | Preserved prepared geometry across measured entry reclaim. | [9be300a0](https://github.com/aphelion105/northlight/commit/9be300a0147c0b8fc8cc2eefbfb4598dc5d26bab) |
| [C] | Documented measured entry reclaim and offline rotation validation. | [ac26de58](https://github.com/aphelion105/northlight/commit/ac26de58bf56c189c405f0ddddec3319d8e61de0) |
| [C] | Reduced EVENT queue waits and cold material setup. | [e1faedb7](https://github.com/aphelion105/northlight/commit/e1faedb7f0329663ec1ec86a8b83f70b002068fc) |
| [C] | Kept renderer identity reproducible. | [5e22c5a3](https://github.com/aphelion105/northlight/commit/5e22c5a3d32e8a7b8538ed22d9b8bb7307bc238c) |
| [C] | Documented EVENT wait and material rotation validation. | [26280b27](https://github.com/aphelion105/northlight/commit/26280b277b27109e29bfb442ccf363a5d16e6a3a) |
| [C] | Avoided unrelated EVENT waits and reused verified material buffers. | [caaae4ef](https://github.com/aphelion105/northlight/commit/caaae4ef4c006098bcabbee474260e070e01babd) |
| [C] | Documented camera rotation replay measurements and delivery. | [36e3a422](https://github.com/aphelion105/northlight/commit/36e3a4225e0474c72971f81407a3148df1a7b861) |
| [C] | Profiled terrain coverage API calls outside raw effect scopes. | [848b9125](https://github.com/aphelion105/northlight/commit/848b9125587fda9c78db8e6cc4d2c2f9627d4af9) |
| [C] | **Merge** · Merged latest upstream AO fixes and early shadow culling. | [61d99107](https://github.com/aphelion105/northlight/commit/61d991071cacce7622a68e7e2f4e2f01dfa744d9) |
| [C] | Shared exact decoded terrain indices within existing cache limits. | [0731f4f1](https://github.com/aphelion105/northlight/commit/0731f4f158820bb8caddb3287d4ba2defb31032d) |
| [A] | Registered decoded terrain sharing regression in test discovery. | [2edeb0c8](https://github.com/aphelion105/northlight/commit/2edeb0c8e0addd4930e8abafa6c105bc9243eaa5) |
| [C] | Documented measured terrain sharing and final integration validation. | [bb33c214](https://github.com/aphelion105/northlight/commit/bb33c214f3f93b984b92e7d9a9ee413e4dcc333f) |
| [C] | **Merge** · Merged upstream PR 89 while preserving rotation diagnostics. | [17ae4b32](https://github.com/aphelion105/northlight/commit/17ae4b32f800f5a793de8f479f25aed1b59d80ba) |

### 2026-10-24

18 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reduced capture allocations and added opt-in AO quality. | [1fda0271](https://github.com/aphelion105/northlight/commit/1fda0271917e83b41e7c1bcf0214893a3fb5cfea) |
| [C] | Documented rotation evidence, AO acceptance and PR 89 preservation. | [91b9f27a](https://github.com/aphelion105/northlight/commit/91b9f27a4d3931e9586febf646b37c90efd6146b) |
| [C] | Reduced capture copies and traced command starvation. | [e15cc6db](https://github.com/aphelion105/northlight/commit/e15cc6dbf914166c697bfdb743509f55b8c3e263) |
| [C] | Reported rotation stalls and cache capacity acceptance. | [0cac1602](https://github.com/aphelion105/northlight/commit/0cac16028513f93d70a49117aca672910162b724) |
| [C] | Traced rotation producer stalls and avoided redundant cache relief. | [af006785](https://github.com/aphelion105/northlight/commit/af006785b77acde7859687e9ea9f9af6a506c902) |
| [C] | Recorded private rotation build and focused acceptance. | [d4b51c14](https://github.com/aphelion105/northlight/commit/d4b51c14c2f41fe1c5eae31a70699cf1285b21f8) |
| [C] | Traced shadow and light submission and prepared native scene inputs. | [a2512934](https://github.com/aphelion105/northlight/commit/a2512934097647317dee0a2a3cf82f28934eeea7) |
| [C] | Recorded private scene build and cache-capacity decision. | [1fb6de97](https://github.com/aphelion105/northlight/commit/1fb6de97ad848bb105d5aa18028c37dbdf807661) |
| [A] | Added isolated replay inputs and bounded capture diagnostics. | [91cfd0b9](https://github.com/aphelion105/northlight/commit/91cfd0b91751878237e582d35721d108dd16fb93) |
| [C] | Verified replay host ABI and recorded cache capacity evidence. | [91c10d2d](https://github.com/aphelion105/northlight/commit/91c10d2d4acf4806eb696b34fd6229cd61105b97) |
| [F] | Corrected snapshot consistency and captured matching inputs for replay. | [405a9de2](https://github.com/aphelion105/northlight/commit/405a9de229c4ea1df5c4e2f66ec698b2c80ad6a9) |
| [F] | Corrected snapshot diagnostic integration and format arguments. | [e1b642e9](https://github.com/aphelion105/northlight/commit/e1b642e9d3c455d45741e33c21e89a6c5912d058) |
| [C] | Recorded snapshot and replay-input acceptance with build artifacts. | [1feb6ae8](https://github.com/aphelion105/northlight/commit/1feb6ae821319429136632b2e39dcebab29822c6) |
| [C] | Staged exact static scene inputs for the private replay host. | [67d38561](https://github.com/aphelion105/northlight/commit/67d385617af8dc3ce7242f1afadc3053d035c116) |
| [A] | Added bounded native snapshot capture and private replay bridge. | [78f20cf4](https://github.com/aphelion105/northlight/commit/78f20cf4d0c93d70136fd259290ce5606279b677) |
| [A] | Added snapshot-scoped native texture aliases and strict replay acceptance. | [e3dd2664](https://github.com/aphelion105/northlight/commit/e3dd266481282752d7c4f3df675bb564bcd5320e) |
| [C] | Required observed client code correspondence for private native replay. | [bdf90530](https://github.com/aphelion105/northlight/commit/bdf90530269ba4c08813a1c72abde07c9e450f89) |
| [C] | Preserved angle-dependent light sources and conservative caster bounds. | [c568dea4](https://github.com/aphelion105/northlight/commit/c568dea4ff12bc50a7016822869a10c8d9286584) |

### 2026-10-25

6 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Checkpointed material seam, local light and memory boundary work before upstream sync. | [a7b42e54](https://github.com/aphelion105/northlight/commit/a7b42e542363b897bac9eae0ee968aee635926c7) |
| [C] | **Merge** · Merged upstream settings overlay while preserving renderer integration. | [f87b442a](https://github.com/aphelion105/northlight/commit/f87b442aca8d66139ab6abcee70c3a2410bf538f) |
| [C] | Preserved material controls and HDR state in the native settings overlay. | [bc67714d](https://github.com/aphelion105/northlight/commit/bc67714d7e22c01e017442bc6c5ac22e6ddc5ec6) |
| [F] | Stabilized terrain normal frames and reduced material and world shading work. | [00be1da9](https://github.com/aphelion105/northlight/commit/00be1da96ab51c0a1fa905f40645ee04aebe25e0) |
| [C] | Audited projected draw visibility and preserved native shadow fallbacks. | [fe4818da](https://github.com/aphelion105/northlight/commit/fe4818da3e9bcc9ae946e8335c125e6b3ce2cd92) |
| [C] | Culled distant material captures with tracked position bounds and reused unchanged geometry. | [199c2401](https://github.com/aphelion105/northlight/commit/199c2401dcacc78b9e2926894f1b7834ea2da8f3) |

### 2026-10-26

42 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Retained bounded material replay residency during builder demand. | [4520044e](https://github.com/aphelion105/northlight/commit/4520044eed284ce6120f37e61ad3272446d56437) |
| [C] | Kept the full bounded replay cache during builder demand. | [7a3200f8](https://github.com/aphelion105/northlight/commit/7a3200f8160391f23028d75031bbe62f2a347469) |
| [C] | Kept deferred material packets batched during builder demand. | [8c064e03](https://github.com/aphelion105/northlight/commit/8c064e03a67823c3989bf28504f52dd8467d5ac4) |
| [C] | Preserved material GPU residents across demand entry and trim. | [c82a42d8](https://github.com/aphelion105/northlight/commit/c82a42d8e28c5f286319d216a1f5c2fd0a6b2020) |
| [R] | Retired demand snapshot CPU storage after owner-thread COM release. | [6d37ec2a](https://github.com/aphelion105/northlight/commit/6d37ec2a1d8810a2f5dae45cb9daeddcf92e9d89) |
| [C] | Avoided intermediate SDR resets while HDR is active. | [997daa2c](https://github.com/aphelion105/northlight/commit/997daa2c0508669c33c888c42f4615b71a3976b9) |
| [C] | Skipped provably empty regional fog heights without reducing quality. | [5dd706ab](https://github.com/aphelion105/northlight/commit/5dd706abdf2627d377ff11fcf040bc87a5c7fc7f) |
| [C] | Profiled device Reset teardown and backend stages. | [3856b581](https://github.com/aphelion105/northlight/commit/3856b5815b924e0e1b0ea64b9d55ceb425eadae8) |
| [C] | Made terrain coverage native-compatible and reduced bound gates. | [6c79e93f](https://github.com/aphelion105/northlight/commit/6c79e93f47bdbf29a9291ec681268c5d2412e1b0) |
| [C] | Skipped small cloud noise above the actual bank height. | [24cadcb3](https://github.com/aphelion105/northlight/commit/24cadcb325b69d7f17bea2f0fb385d0755d017a2) |
| [C] | Pumped pending EVENT flushes before client retry loops. | [6bdfaae4](https://github.com/aphelion105/northlight/commit/6bdfaae477e9dde83d47b01b17b633bac566701b) |
| [C] | Kept normal EVENT waits inside the pumped deadline. | [637ae0f7](https://github.com/aphelion105/northlight/commit/637ae0f7ec3cd94154c5f3396f3fe38a60c7a3f3) |
| [C] | Inlined exact terrain position revalidation. | [9dc73550](https://github.com/aphelion105/northlight/commit/9dc73550532685093e93558791aaf746512ac793) |
| [C] | Vectorized exact strided position bounds with scalar edge fallback. | [0cc95849](https://github.com/aphelion105/northlight/commit/0cc9584975ff05ef1e3f9a80239241cb2f754db9) |
| [C] | Moved noncritical material CPU cleanup off-frame and retained spatial retry backoff. | [05320847](https://github.com/aphelion105/northlight/commit/0532084787d3fe9a5ea1238da744f6b270a08ca4) |
| [C] | Batched pressure-boundary CPU retirements without starving material cleanup. | [bcbcab08](https://github.com/aphelion105/northlight/commit/bcbcab0833e89973fe7b6f2bfed46cbb6b264aa2) |
| [C] | Reused exact cold terrain index plans without retaining old positions. | [ba15cab2](https://github.com/aphelion105/northlight/commit/ba15cab2b470d4a7321a158f2e09e60bd0841730) |
| [C] | Reused verified terrain offsets and measured turnover in the bounds cache. | [9e54deec](https://github.com/aphelion105/northlight/commit/9e54deec0bc7f0dbec5144db9f46ae4791fc993d) |
| [C] | Skipped fog shader work before the authored near fade. | [455aec6d](https://github.com/aphelion105/northlight/commit/455aec6d6fe27f80a6dc44b65a8d71cd0f83a324) |
| [C] | Shared current terrain position bounds with material range checks. | [867ed487](https://github.com/aphelion105/northlight/commit/867ed4877a9c3ff7b30292d557bd557929ebea85) |
| [R] | Retired terrain cache payloads outside noncritical render boundaries. | [c9a89ead](https://github.com/aphelion105/northlight/commit/c9a89ead6acc6b6ba5f755b0f793ca80c891b148) |
| [C] | Preserved native solar core and glare colors. | [76771578](https://github.com/aphelion105/northlight/commit/76771578881cb88068ea1c664811d213492d47eb) |
| [C] | Included bounded actor shadow coverage in volumetric fog. | [2e55a9ef](https://github.com/aphelion105/northlight/commit/2e55a9ef47402ddb40d4eeb1f5fa97125d7ac4a3) |
| [C] | Recognized stock body skinning layouts in conservative shadow bounds. | [eef8a220](https://github.com/aphelion105/northlight/commit/eef8a220a7b3281060971e7fe0eb32bdf6250373) |
| [C] | Integrated actor shaft visibility across ray intervals without duplicate attenuation. | [8fcb37ff](https://github.com/aphelion105/northlight/commit/8fcb37ff78999897cc1b73959de56e0001687291) |
| [C] | Profiled scene memory and exposed resource diagnostics in the settings menu. | [393c5332](https://github.com/aphelion105/northlight/commit/393c533240007e8c443a5843ce30928e1be534d9) |
| [C] | Decoupled ambient fog from geometry recovery and admitted builds at 512 MiB. | [7ed7a79c](https://github.com/aphelion105/northlight/commit/7ed7a79c2dd31b5f6dd0ba9074650cdc8e16bf0d) |
| [C] | Captured skipped effect frames and stabilized displacement distance fades. | [8b9d0b77](https://github.com/aphelion105/northlight/commit/8b9d0b77284caca18499b27f7e1a4330b17c9655) |
| [C] | **Merge** · Reconciled the scoped DXVK workaround with current upstream. | [4b6518f5](https://github.com/aphelion105/northlight/commit/4b6518f50d0822ffb730a990176df00153e57536) |
| [C] | Rendered regional fog independently and preserved bounded geometry retries. | [88841bd5](https://github.com/aphelion105/northlight/commit/88841bd517f1a57b9917ba61c372e23a92f2d707) |
| [C] | **Merge** · Merged current main and stabilized displacement camera precision. | [16fe4aa5](https://github.com/aphelion105/northlight/commit/16fe4aa5396b527020242056b51adc0b1a8e7085) |
| [C] | **Merge** · Merged current main with fresh effect captures and memory diagnostics. | [e216930e](https://github.com/aphelion105/northlight/commit/e216930edf331e8930fc47d439d31d836f9f0738) |
| [C] | Preserved native sun core and glare colors independently. | [7e6db7cc](https://github.com/aphelion105/northlight/commit/7e6db7cc0d0d925f39a4a60831f530259649709e) |
| [C] | **Merge** · Merged current main and preserved HDR settings and single-reset behavior. | [47c9f3a2](https://github.com/aphelion105/northlight/commit/47c9f3a21dc2ae5030d1ca1bd660c894fbb5591a) |
| [C] | Kept pending EVENT queries inside bounded message-pumped waits. | [88fb9732](https://github.com/aphelion105/northlight/commit/88fb9732c133b1208c74bb75a74101e87b63f7f5) |
| [C] | Limited deferred material constant copies to referenced registers. | [9caeb95b](https://github.com/aphelion105/northlight/commit/9caeb95b7d3fd4c06e9ddee1a1a304fd34ac1905) |
| [C] | Profiled terrain capture phases and bounded cache work. | [8d8e23fb](https://github.com/aphelion105/northlight/commit/8d8e23fb3ff8ff2e95988fadc165cf8c1b64335c) |
| [C] | Preserved shared material capture, terrain detail and independent local lighting on main. | [c7b6a269](https://github.com/aphelion105/northlight/commit/c7b6a269cce96743e7e8a6ed48a7461adb486b66) |
| [C] | Limited deferred material constant copies to referenced registers. Same lines changed as in `9caeb95b`. | [7a8375bb](https://github.com/aphelion105/northlight/commit/7a8375bb76065871e27fc6071fa10a75434a9471) |
| [C] | Profiled terrain capture phases and bounded cache work. | [81b9a934](https://github.com/aphelion105/northlight/commit/81b9a934eb81288befe4fa4e6f29d4763555b4c4) |
| [C] | Covered shared near occlusion and explicit stub snapshot builds. | [a9699492](https://github.com/aphelion105/northlight/commit/a9699492ebdaad8ca5b5551629d2d123a396939d) |
| [C] | Documented evidence and boundaries for renderer CPU and GPU offload. | [4813515d](https://github.com/aphelion105/northlight/commit/4813515dc24d5861ec4c28dfae71292025dbf1f9) |

### 2026-10-27

41 commits, including 2 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reduced thin actor AO halos while preserving contact and environment occlusion. | [1437ce4e](https://github.com/aphelion105/northlight/commit/1437ce4e4e3c0c325f8de7cb800753bc410666a8) |
| [C] | Crossfaded directional shadow cache updates without retaining actor poses. | [6ae9eab8](https://github.com/aphelion105/northlight/commit/6ae9eab8ebe4766c64cbb1f3f6c2e5db57cc90e5) |
| [C] | Measured held command publications without changing wake policy. | [c4623a09](https://github.com/aphelion105/northlight/commit/c4623a095ab5002d42c87aeb781edbc642964bc6) |
| [C] | Skipped unused vertex auxiliary banks in material packets. | [c0611fe4](https://github.com/aphelion105/northlight/commit/c0611fe4503e9eb31ab4ee3127ce021687343143) |
| [A] | Exposed held command publications in sampled stream diagnostics. | [7643ba18](https://github.com/aphelion105/northlight/commit/7643ba183488c227806267ed0dcd07f184ff41b3) |
| [C] | Audited all world emitter assets and preserved measured source energy. | [7fcb375b](https://github.com/aphelion105/northlight/commit/7fcb375b664fe8b1ba8559feec3d3cf15f283ac5) |
| [C] | Expanded proven bone-attached equipment and creature emitters. | [f0c3d90d](https://github.com/aphelion105/northlight/commit/f0c3d90d79e7cf6b263f7c3169a379ecdee9e794) |
| [C] | Audited actual Dalaran inn candle and tabletop geometry. | [9f50138f](https://github.com/aphelion105/northlight/commit/9f50138fecf08b3932188334a939ae6b82291694) |
| [C] | Staged bounded emitter animation and world light metadata. | [aa0c7c31](https://github.com/aphelion105/northlight/commit/aa0c7c31671a2bb93873140c3d0109d52aee6697) |
| [C] | **Merge** · Merged current upstream while preserving local shadow ownership and shader provenance. | [a09b4e23](https://github.com/aphelion105/northlight/commit/a09b4e23df4fcc46cb23c89a35016697257f4a9f) |
| [C] | Staged bounded point-only transmission coverage from physical surfaces. | [5704eab9](https://github.com/aphelion105/northlight/commit/5704eab9b61f427ad3c5242806309cfff9b17765) |
| [A] | Supported proven large world emitters with bounded metadata policies. | [9b23618e](https://github.com/aphelion105/northlight/commit/9b23618e12a1baaa2cfef08a2fc762c158986dfe) |
| [C] | Reused immutable M2 envelope keys during material capture. | [5eb5c29c](https://github.com/aphelion105/northlight/commit/5eb5c29c74758255c27f833ea912998836340825) |
| [C] | Skipped actor fog traversal behind fully occluded world shadows. | [0982f28c](https://github.com/aphelion105/northlight/commit/0982f28ced58221624455acc16bf6e3ec97ad2d0) |
| [C] | Made material pose differential checks reproducible from checkout. | [2385bece](https://github.com/aphelion105/northlight/commit/2385becea704d33eac658581b54f9452cb43a18f) |
| [C] | Integrated MPQ emitter ownership, bounded flicker and point-only transmission shadows. | [0e56df39](https://github.com/aphelion105/northlight/commit/0e56df39781ed1ade70754c1ff5b8d0695869254) |
| [C] | Sampled native frontend light banks without GPU reads or state changes. | [bd412b50](https://github.com/aphelion105/northlight/commit/bd412b50bd8de060a53f5ada10fc5533fbf81da1) |
| [C] | Discovered active glue backdrops and preserved native light intensity animation. | [7309ac12](https://github.com/aphelion105/northlight/commit/7309ac1223f36d128d245ff59f34c3e60a6cb8db) |
| [C] | Described a measured twelve-month rendering service roadmap. | [3889f15c](https://github.com/aphelion105/northlight/commit/3889f15c1bd1128b4909fcabe33db5224d0a07a3) |
| [C] | Observed native light constant writes independently of getter support. | [6baab2e5](https://github.com/aphelion105/northlight/commit/6baab2e5e90404a8c2aa834e84127f5751085366) |
| [C] | Observed native light constant writes independently of getter support. | [17b3782d](https://github.com/aphelion105/northlight/commit/17b3782d6972ba6fbe7badf452a66c5e45200e06) |
| [C] | Kept static frontend light evidence between sampled frames. | [0490b0ec](https://github.com/aphelion105/northlight/commit/0490b0ecec08a8915c7c817a3600ae1ec54afc8c) |
| [C] | Planned a retained scene renderer within the x86 client. | [cdbb565c](https://github.com/aphelion105/northlight/commit/cdbb565c85b73d0ae4a64c4d5bbf5764c646c983) |
| [C] | Reused verified terrain index reads across cold vertex contracts. | [6975aa34](https://github.com/aphelion105/northlight/commit/6975aa34dc692eabeca1b63056ae526ae98c9910) |
| [C] | Shared persistent GPU geometry between material and shadow passes. | [02897e26](https://github.com/aphelion105/northlight/commit/02897e26f946d6628045bfae8e15b39f0713298b) |
| [C] | Unified device-scoped geometry ownership and native GPU residency. | [02f4a288](https://github.com/aphelion105/northlight/commit/02f4a288f3e766d21f343d2ee01ecca230e69ae6) |
| [C] | Traced stationary particle lighting throughout diagnostic sessions. | [dbda9f31](https://github.com/aphelion105/northlight/commit/dbda9f31313a30e177684b26478089ed27cc4751) |
| [C] | Reduced material capture overhead and reused deformation preparation. | [51f01070](https://github.com/aphelion105/northlight/commit/51f01070360b0576dfd7e7540a079158495548ec) |
| [C] | Culled empty fog intervals and streamlined material texture preparation. | [b20574d2](https://github.com/aphelion105/northlight/commit/b20574d28f52ce62bcd69214cfdeed5eebc14cfc) |
| [C] | Reduced regional fog construction and fitting overhead. | [3295a9b7](https://github.com/aphelion105/northlight/commit/3295a9b7140ca8e6c74661e66d1f6602ceb8eb45) |
| [C] | Reused validated material deformation and texture preparation. | [f06c0b68](https://github.com/aphelion105/northlight/commit/f06c0b6833483732bf415295cc7650e3738ee354) |
| [C] | Reduced repeated renderer preparation and frame bookkeeping. | [f7701558](https://github.com/aphelion105/northlight/commit/f77015581dbf22d2a69776a3c59552f2384b9a13) |
| [C] | Avoided stalled NVIDIA present waits on DXVK 3.1.1. | [1f270b99](https://github.com/aphelion105/northlight/commit/1f270b99897cb7d517a19cc6fde3f98554a5c855) |
| [C] | Avoided stalled NVIDIA present waits on DXVK 3.1.1. Same lines changed as in `1f270b99`. | [976e6c93](https://github.com/aphelion105/northlight/commit/976e6c933a987ff0968447b8d1d77f90bd6a92a1) |
| [A] | Added an independent native ground-shadow visibility toggle. | [7e63c725](https://github.com/aphelion105/northlight/commit/7e63c7252552f8da5c0d25bd448b4bc88754b959) |
| [C] | **Merge** · Merged 976e6c93 into rotation followup 0740 (avoid stalled NVIDIA present waits on DXVK 3.1.1). | [4c96d303](https://github.com/aphelion105/northlight/commit/4c96d30314fbe706c5bae865fe4b1cec53bd9b6d) |
| [C] | Specialized supplemental rain and snow shaders. | [c6dde816](https://github.com/aphelion105/northlight/commit/c6dde816def96b27ed1c538bd754d5b79c382201) |
| [F] | Fixed weighted skin bounds with palette definitions. | [bbc2b6e8](https://github.com/aphelion105/northlight/commit/bbc2b6e89d6b274df249d2175d21fb6dc23d7742) |
| [A] | Added rain and snow effects on the camera lens. | [12fc49b5](https://github.com/aphelion105/northlight/commit/12fc49b56a6bf4eef09fc29e4af9a282e41b1cb5) |
| [C] | Aligned rain lens motion and scale with reference. | [de9cac3b](https://github.com/aphelion105/northlight/commit/de9cac3bebbf774988649c67b82e321781a01001) |
| [A] | Registered lens and material palette regression tests. | [614a668b](https://github.com/aphelion105/northlight/commit/614a668b22453c924d88614503c13ebc1aeb453d) |

### 2026-10-28

50 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reduced command stream and mirror flag bookkeeping. | [60036a8a](https://github.com/aphelion105/northlight/commit/60036a8a5670584c57e19922f18739f25e1b88c3) |
| [C] | Reduced allocations for GPU scene lookups and batches. | [8ba56520](https://github.com/aphelion105/northlight/commit/8ba56520f0f97690292c3ef848e072aa09abd4b8) |
| [C] | Cached particle-light ranking scores before sorting. | [fa959f14](https://github.com/aphelion105/northlight/commit/fa959f1400a1367dcbb124705431e5405ad2e939) |
| [C] | Reduced work for local light visibility and batch setup. | [31421cd9](https://github.com/aphelion105/northlight/commit/31421cd9ae75d9ec38ccdf22c677257e6aa7c8ca) |
| [C] | Rechecked GPU upload limits after nested admission. | [6829e9cf](https://github.com/aphelion105/northlight/commit/6829e9cf0c6f09e7b94605dcb300eb6faa93e42a) |
| [C] | Reduced GI preparation and atlas publication overhead. | [fd8f1c7f](https://github.com/aphelion105/northlight/commit/fd8f1c7f6a67bb3cfe84dacdc1f464c478088335) |
| [C] | Stopped weather texture scans after verified matches. | [01d53bf8](https://github.com/aphelion105/northlight/commit/01d53bf8b0920dc09b19f53ffc2c482c5e6d1101) |
| [C] | Reduced regional fog loading and field preparation. | [69ac3138](https://github.com/aphelion105/northlight/commit/69ac31387fcd94781e8bf0bc38257c84ce79d53b) |
| [C] | Reused cloud noise preparation and sampling work. | [327ccb90](https://github.com/aphelion105/northlight/commit/327ccb90d8efb8de6913b846f9db62db5fb71e95) |
| [C] | Avoided repeated inactive and interpolation fog work. | [42587c98](https://github.com/aphelion105/northlight/commit/42587c985ce5129779c4f70ce434e7cb8e10ec09) |
| [C] | Reduced material capture and texture preparation overhead. | [c465b7c5](https://github.com/aphelion105/northlight/commit/c465b7c596f527ccd7d1ea6968d5f08d18910b54) |
| [C] | Avoided a redundant scan when transferring shared GPU batches. | [e2872a35](https://github.com/aphelion105/northlight/commit/e2872a35b12cb94ac20afe8f46a0028e8cf2b012) |
| [C] | Retained GPU batches still shared by another render pass. | [f4805210](https://github.com/aphelion105/northlight/commit/f48052101bdd53c8fcb1218a03ee3570c79e5785) |
| [C] | Used explicit narrow paths in scene cache regression fixtures. | [04142abe](https://github.com/aphelion105/northlight/commit/04142abecd003e59018cacd88250540ffd220a59) |
| [C] | Let proven WMO lamps illuminate through their own glass. | [47e01092](https://github.com/aphelion105/northlight/commit/47e0109255ca9d25b1046d7b544a843452f533e0) |
| [A] | Added an isolated Dalaran address-space pressure replay. | [cb93859c](https://github.com/aphelion105/northlight/commit/cb93859cc0e25d73734b8167f9d137d8890e742a) |
| [F] | Fixed cube-shadow stripes on oblique receivers. | [3917fdaf](https://github.com/aphelion105/northlight/commit/3917fdaf48c008ce24c3dc673e04569109874bef) |
| [C] | Preserved separate evidence for repeated shadow regressions. | [1cb16662](https://github.com/aphelion105/northlight/commit/1cb166628858fd48b5cff47a8c9ccf4bea3dbf34) |
| [C] | Reduced GTAO halos from isolated foreground occluders. | [f1244583](https://github.com/aphelion105/northlight/commit/f12445837ca0231c7342ddfe096b697835a2d148) |
| [C] | **Merge** · Integrated emitter discovery and fixed missing Scourge lighting. | [c7d72c34](https://github.com/aphelion105/northlight/commit/c7d72c34065b4a76aa4a6432502da262b965ea64) |
| [A] | Added coalescing weather lens droplets and fire-driven snow melting. | [552ccf22](https://github.com/aphelion105/northlight/commit/552ccf225113fbd1c8ceeb57b27bdcfde739e6fb) |
| [C] | Compacted oversized cold scene vectors before page preparation. | [bf3bc6b6](https://github.com/aphelion105/northlight/commit/bf3bc6b699928d4f037bedbf1017be42a9e9b06a) |
| [C] | Kept screen atmosphere independent of scene resource pressure. | [0a459664](https://github.com/aphelion105/northlight/commit/0a4596646dd9c36cb04ff96bde9fa3a61aa22346) |
| [C] | Preserved point-only light ownership in shared mesh batches. | [afdfae69](https://github.com/aphelion105/northlight/commit/afdfae69e1c546b87f9711ea87ede5de12ccae09) |
| [C] | Specialized zero-source atmospheric fog without changing its image. | [ad7bb9fd](https://github.com/aphelion105/northlight/commit/ad7bb9fd5ada1994428910ce21f956648d8245aa) |
| [C] | Trimmed large material constant palettes with bounded chunk comparisons. | [e7bfa631](https://github.com/aphelion105/northlight/commit/e7bfa631cd372592d4c3accd078dbdef65315ff2) |
| [C] | Avoided allocations in the first actor vertex distance preflight. | [4bc83d6c](https://github.com/aphelion105/northlight/commit/4bc83d6cc170460a1688ae27f8b0783288004ea9) |
| [C] | Used bounded stack bindings for transient vertex evaluation. | [aa00c026](https://github.com/aphelion105/northlight/commit/aa00c026b1bbe4951ab5603fcd2a93d85681ca61) |
| [C] | Reused actor worker scratch buffers across packets. | [f4f4bc15](https://github.com/aphelion105/northlight/commit/f4f4bc15d3c45c2770b09017c0a602c2f6e02711) |
| [C] | Shared immutable actor position and UV programs with GI packets. | [cd5241b1](https://github.com/aphelion105/northlight/commit/cd5241b1ab82513f3d35303ad9aea1f9ba8e43fc) |
| [C] | Precomputed vertex kernel input dependency masks. | [116d7322](https://github.com/aphelion105/northlight/commit/116d73224b7574b3f718db53f72e4077700fdd10) |
| [C] | Memoized complete replay constant-bank validity. | [9480c7e2](https://github.com/aphelion105/northlight/commit/9480c7e205c43a2a2d28fa65a8abef0e564c89dc) |
| [C] | Used decoded kernels for stationary actor pose samples. | [f533a7ba](https://github.com/aphelion105/northlight/commit/f533a7ba082691716c8f5ed872fd7510cc0218eb) |
| [C] | Specialized exact single-source local surface lighting. | [eeb5119f](https://github.com/aphelion105/northlight/commit/eeb5119ff695577fb7d7b06a5be789ae4cf974a9) |
| [C] | Kept actor kernel metadata within its original footprint. | [da740d2f](https://github.com/aphelion105/northlight/commit/da740d2fe0fc04c264d1507d1a8e649e8679c2e6) |
| [F] | Restored discovery and fog shader wiring checks. | [3d7b8042](https://github.com/aphelion105/northlight/commit/3d7b8042f1ba8526d6d89346bb6daf9ada7d8aa0) |
| [F] | Recovered atmosphere resources after transient memory failures. | [bf725767](https://github.com/aphelion105/northlight/commit/bf72576774e87995a543a2aa3e91ef20ed319265) |
| [C] | Throttled atmosphere allocation retry warnings. | [a094b428](https://github.com/aphelion105/northlight/commit/a094b428b43abef7d9601d890c6c4babea19a060) |
| [C] | Reclaimed scene caches against the lifted memory budget. | [f9272ada](https://github.com/aphelion105/northlight/commit/f9272ada7405e2c65e614aa76e674b8d589a04a2) |
| [C] | Reduced cold local geometry growth under fragmented memory. | [acd58aae](https://github.com/aphelion105/northlight/commit/acd58aae307072c3d3bd28b9f65c375fc42198b3) |
| [C] | Built fragmented shadow meshes in bounded chunks. | [56475156](https://github.com/aphelion105/northlight/commit/5647515622cf2e636659b93cccdb0c1d841df049) |
| [C] | Built local ray geometry in bounded chunks under fragmentation. | [93bb2f5c](https://github.com/aphelion105/northlight/commit/93bb2f5cc0b55b4a7c81c1f438a7dddef4000ee3) |
| [C] | Admitted bounded scene builds with less entry headroom. | [fbc88011](https://github.com/aphelion105/northlight/commit/fbc880112678ab58dc30ddea8ec9e161ff3d3f51) |
| [C] | Kept distant effects when the local region is empty. | [65583849](https://github.com/aphelion105/northlight/commit/65583849cb217fb0c720c92b73a1aa6aded09c3f) |
| [C] | Counted only new GPU page buffers in upload admission. | [5389566b](https://github.com/aphelion105/northlight/commit/5389566bfa3dc5ce1b5c5ec6e510cb948c92f001) |
| [C] | Released consumed terrain blocks during bounded shadow assembly. | [d2ff8830](https://github.com/aphelion105/northlight/commit/d2ff88308d8b2bf6463b2c8fcfa7beb9a34be834) |
| [C] | Kept displaced M2 glow aligned with its base pass. | [80185883](https://github.com/aphelion105/northlight/commit/801858831e474671709ae2eaafd3516519b8758f) |
| [C] | Reduced cold scene upload and recovered under memory pressure. | [db515e43](https://github.com/aphelion105/northlight/commit/db515e437aa12f58e9c549b8dc093a945b47958b) |
| [C] | Kept actor shadows aligned with continuous celestial motion. | [5c145b66](https://github.com/aphelion105/northlight/commit/5c145b66d9d466a3b8c2b6236d1b0d1e43cced93) |
| [C] | Traced bounded Reset call stacks above graphics wrappers. | [6a28ef24](https://github.com/aphelion105/northlight/commit/6a28ef24d02fff181fa0b6a0ec28b501021b6c7c) |

### 2026-10-29

30 commits, including 2 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Preserved skybox cloud order and fixed material/light shadow eligibility. | [9537631c](https://github.com/aphelion105/northlight/commit/9537631c8765f4d44fe0ff12e7aa08b77d91d805) |
| [C] | Reduced render-thread light and GI overhead without reducing quality. | [240f7c41](https://github.com/aphelion105/northlight/commit/240f7c41d61744e602429df2411e31bd142dc4a9) |
| [F] | Retained low-memory lighting and self-lit M2 radiance. | [6b915b71](https://github.com/aphelion105/northlight/commit/6b915b71d1a5ac9cbdddb0061b1f497335c77e9e) |
| [F] | Stabilized scene regions under camera orbits and reused fresh memory witnesses. | [dfa4c0b7](https://github.com/aphelion105/northlight/commit/dfa4c0b783cee47afb36c70caeadc36b27022e14) |
| [C] | Skipped empty actor-shadow intervals in volumetric fog and clouds. | [c16d4979](https://github.com/aphelion105/northlight/commit/c16d497941ec786bbc62a2d63cf134c6d653ef00) |
| [F] | Restored CPU coverage for current renderer paths. | [c03fec87](https://github.com/aphelion105/northlight/commit/c03fec873602463265ada22c63990701514b445c) |
| [C] | Loaded optional tooling on demand and isolated generated client fixtures. | [ac99f72f](https://github.com/aphelion105/northlight/commit/ac99f72f62ae97240151c0047fa5e65b4d8a42ae) |
| [C] | Pinned reproducible StormLib sources and hash them consistently across hosts. | [34588547](https://github.com/aphelion105/northlight/commit/34588547b9e4c82cca58ff83e1a3470637f188b9) |
| [C] | **Merge** · Reconciled vegetation alpha replay with current upstream settings and shaders. | [e64cd367](https://github.com/aphelion105/northlight/commit/e64cd367a419e9b30f027dd791e259ba23c1a85c) |
| [C] | **Merge** · Reconciled local-source shadows with upstream settings and shader manifests. | [be36ddeb](https://github.com/aphelion105/northlight/commit/be36ddeb7f1cee3aeb4c9e9b697d185cab2ec181) |
| [C] | Verified preservation of all three user profile files in packages. | [1733fa08](https://github.com/aphelion105/northlight/commit/1733fa08d6c9afbaf43cf680d32fe46284d794e0) |
| [C] | Kept high-detail actor shadows aligned with continuous celestial motion. | [1d42bd8d](https://github.com/aphelion105/northlight/commit/1d42bd8d6a889ff5f53158bae45b72d8ba9b3329) |
| [F] | Restored native sky cloud order and recovered fresh sky-only camera context. | [577278db](https://github.com/aphelion105/northlight/commit/577278db63e2aa7b72ae22d3eb98c2e9cc6440d8) |
| [C] | Bounded local scene geometry and recovered fragmented worker builds. | [5a474471](https://github.com/aphelion105/northlight/commit/5a474471faef0faf8bde277f0fcd5d342fbb843d) |
| [C] | Reduced GTAO halos from isolated foreground silhouettes. | [3977bd70](https://github.com/aphelion105/northlight/commit/3977bd702f6aab1c671c58f2b53f0405d6d08bd1) |
| [C] | Reduced exact fog preparation work with bounded scratch. | [c5046151](https://github.com/aphelion105/northlight/commit/c5046151740ee4e0303882bbdfeae83aa408f75b) |
| [C] | Exercised exact water masks in fog preparation checks. | [c8206190](https://github.com/aphelion105/northlight/commit/c8206190d6b6745bcd93b6c96baeb5abb8d8ab05) |
| [C] | Checked current assembly failure contracts and preserved installer profiles. | [1de3d8b5](https://github.com/aphelion105/northlight/commit/1de3d8b5921c363803a901e6b0e4d853edf82356) |
| [F] | Prevented scene-texture passes from starting HDR UI composition. | [7a2a9816](https://github.com/aphelion105/northlight/commit/7a2a981664272a9c9776f11d960bab07be878f28) |
| [C] | Kept scene-sampling screen passes before the HDR UI boundary. | [befe1c19](https://github.com/aphelion105/northlight/commit/befe1c1936c473e445b55ccf3e6c910bd9dc7742) |
| [C] | Bounded scene entry staging under address-space pressure. | [7d081f82](https://github.com/aphelion105/northlight/commit/7d081f8226e64e0b86a6e83779a259ff7195d683) |
| [C] | Verified native HDR helpers and measured boundary overhead. | [282345ce](https://github.com/aphelion105/northlight/commit/282345ce81253eefa5c4267f0129bb06ef057e31) |
| [C] | Kept generated device code byte-stable across Windows and Linux. | [dad8ef45](https://github.com/aphelion105/northlight/commit/dad8ef45e7485433c28884471b42046c94aec6d5) |
| [C] | Matched mesh reuse to resource lifetime requirements. | [7b362630](https://github.com/aphelion105/northlight/commit/7b3626307ae51bcc92328a8bcdc94ea0a7cf02d9) |
| [C] | Distinguished DEFAULT target VA admission from dynamic backing. | [e4e8474f](https://github.com/aphelion105/northlight/commit/e4e8474ff12f6dc37b310151edd9f3daa62b51ad) |
| [C] | Verified native HDR helpers and measured boundary overhead. Same lines changed as in `282345ce`. | [a456e70d](https://github.com/aphelion105/northlight/commit/a456e70dac0f1f8e3516fe8c0ab7aa7216a51381) |
| [C] | Shared immutable pressure texels and stream upload payloads. | [4ad31ac1](https://github.com/aphelion105/northlight/commit/4ad31ac1c6b2ac657e575cc8a24f462d3c3b2e14) |
| [C] | Completed bounded scene upload and scoped Reset recovery. | [d652734b](https://github.com/aphelion105/northlight/commit/d652734b3825b9047be5940935e033613f2ab7c2) |
| [A] | Registered pressure staging and immutable texel regression tests. | [3c945f8f](https://github.com/aphelion105/northlight/commit/3c945f8fbd4259aa9a34544b09c14c8676f857ea) |
| [C] | Updated recovery lifecycle audits and D3D9 test stubs. | [fc94c3a3](https://github.com/aphelion105/northlight/commit/fc94c3a3b7b3e56de77e7dba28844fc6c9e863fc) |

### 2026-10-30

46 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Kept pressure scene replay bounded across repeated Reset. | [e735dd0b](https://github.com/aphelion105/northlight/commit/e735dd0b04bdb3cfd41dcf07239237cd3ac23d83) |
| [C] | Kept mirror generator parity tests read-only. | [83d43ed0](https://github.com/aphelion105/northlight/commit/83d43ed0423ea82fbdd9d0f243ad9cf80e13b0ac) |
| [C] | Recorded combined recovery validation and paired upload costs. | [0fa71347](https://github.com/aphelion105/northlight/commit/0fa713477d5a88763b12416db8f2bdbc1a31172f) |
| [C] | Retained short master-effect hotkey presses between frames. | [cac1c2cc](https://github.com/aphelion105/northlight/commit/cac1c2cc4206bfbad1b64d2bca1c74a05a7be29a) |
| [C] | Kept validation compatible with retained F10 events and custom output. | [a4a522f7](https://github.com/aphelion105/northlight/commit/a4a522f73599f471157e247ae49e632fbdc7f25c) |
| [C] | Skipped zero-footprint High GTAO taps without changing output. | [9b5b5375](https://github.com/aphelion105/northlight/commit/9b5b537513c365e60df454d180cf729b960a0a1e) |
| [C] | Prepared conservative point-shadow clip planes once per cube. | [bf6f3483](https://github.com/aphelion105/northlight/commit/bf6f348340b6c08a77d153a628059fbd70fddc92) |
| [C] | Recorded combined GPU and installer validation. | [a2a4911d](https://github.com/aphelion105/northlight/commit/a2a4911d7ced8a38a1681d3c42b11599b8e89549) |
| [C] | Skipped High GTAO zero-weight taps before depth sampling. | [7871c40e](https://github.com/aphelion105/northlight/commit/7871c40efe3d43df5b77c0a728509ac13899ad94) |
| [C] | Retained short effect-toggle key edges until the frame boundary. | [ccdea5d8](https://github.com/aphelion105/northlight/commit/ccdea5d8d31dd5b39219f8c5c50358cf1f1f9f1c) |
| [C] | Prepared conservative point-shadow clip planes once per cube. | [092b43de](https://github.com/aphelion105/northlight/commit/092b43de060060edd8d06775cec5f40979757d8f) |
| [C] | Distinguished qualified diagnostic flags in draw-gate audits. | [ca3846bd](https://github.com/aphelion105/northlight/commit/ca3846bd6430e98b26e0655711d8ac8570d99891) |
| [C] | Validated actor AO against the independent GTAO silhouette base. | [92e8d4b4](https://github.com/aphelion105/northlight/commit/92e8d4b482c4a38a4caa4de18668e0297093fe1e) |
| [C] | Validated point-transmission masks on an independent GPU device. | [a8d33d9c](https://github.com/aphelion105/northlight/commit/a8d33d9c968d6b6ac20c5f53bbddf00c53fe8840) |
| [C] | Packed independent GI probe textures with exact SSE2 stores. | [748a18bd](https://github.com/aphelion105/northlight/commit/748a18bda64182b1e26ff146e25bf7d9b6250e5f) |
| [C] | Packed independent GI probe textures with exact SSE2 stores. | [aa920935](https://github.com/aphelion105/northlight/commit/aa920935115dd3a058bc1ef655f9dfb0dcea9874) |
| [C] | Batched exact cloud generation and fog support reductions. | [51e64251](https://github.com/aphelion105/northlight/commit/51e64251810ab7a753f6952b929ec610cc51e05e) |
| [C] | Updated screen GPU oracle to live mesh-page admission. | [7828f590](https://github.com/aphelion105/northlight/commit/7828f5903d63a25b86f92e936ae5c721b5495307) |
| [C] | Batched exact cloud generation and fog support reductions. | [30badfcc](https://github.com/aphelion105/northlight/commit/30badfccf584e560268da401e0750befb320ed66) |
| [C] | Captured verified blended grass with fade-preserving shadow coverage. | [942849aa](https://github.com/aphelion105/northlight/commit/942849aa928d4c73868616f632cf9c1f8da15ba3) |
| [C] | Captured verified blended grass with fade-preserving shadow coverage. | [afdf690f](https://github.com/aphelion105/northlight/commit/afdf690f4d704f05c334d62eb3f47619fde79ef1) |
| [C] | Separated scene-storage correctness from performance acceptance. | [99edf0ce](https://github.com/aphelion105/northlight/commit/99edf0ce8cc2d8035c451bf922f807d73307013d) |
| [C] | Covered legacy alpha modes and native grass rejection controls. | [85c3b1a3](https://github.com/aphelion105/northlight/commit/85c3b1a3d927ed0abd9c9e9a3c97ba85c6470c71) |
| [C] | Required an explicit flag for probe differential benchmarks. | [05b38559](https://github.com/aphelion105/northlight/commit/05b38559139d16b746f0c16e1f9b0a161f2bb211) |
| [C] | Covered legacy alpha modes and native grass rejection controls. Same lines changed as in `85c3b1a3`. | [a9c23f10](https://github.com/aphelion105/northlight/commit/a9c23f103e95f01d1c2e9e771046123cd408729a) |
| [C] | Separated scene-storage correctness from performance acceptance. Same lines changed as in `99edf0ce`. | [f88f5c13](https://github.com/aphelion105/northlight/commit/f88f5c13e1c966c770220b2da99320a9e1334f4d) |
| [C] | Required an explicit flag for probe differential benchmarks. | [e44fb6c9](https://github.com/aphelion105/northlight/commit/e44fb6c92252608e2b1191d53c4255b4ac576f34) |
| [C] | Documented independent review boundaries and combined recovery coverage. | [e26d8588](https://github.com/aphelion105/northlight/commit/e26d85885cf05830d2a2dee3e52802acaee876c8) |
| [C] | Separated grass draw limits from dense-field frame admission. | [de2be4c2](https://github.com/aphelion105/northlight/commit/de2be4c216fa6804ecf02b453a6931b87d8475ae) |
| [C] | Retained cached point-shadow terrain across native camera culling. | [b82a697c](https://github.com/aphelion105/northlight/commit/b82a697c6553725e4098236f0588685187c48195) |
| [C] | Kept dense grass fields inside a separate bounded frame allowance. | [25a6ebf4](https://github.com/aphelion105/northlight/commit/25a6ebf4d2b6b76b34c3942900a4adda703c7c7b) |
| [C] | Kept point-shadow terrain independent of native camera chunk visibility. | [dcd47d03](https://github.com/aphelion105/northlight/commit/dcd47d03e7df5878c30c13a1a71df16ea44d7af3) |
| [C] | Kept production diagnostics free of snapshot microbenchmarks. | [a23c2ce8](https://github.com/aphelion105/northlight/commit/a23c2ce818fc4384fc25b3ce740ca3faeeb37d33) |
| [R] | Removed render-thread snapshot benchmarks and ranked remaining effect costs. | [d97ee4f7](https://github.com/aphelion105/northlight/commit/d97ee4f75193760e50df7ce7d5303cae0bfdd2ba) |
| [C] | Folded fixed AO blur proof coordinates without changing samples. | [f9c58f1d](https://github.com/aphelion105/northlight/commit/f9c58f1d4420beef15374bf3d7cc32c796aa5648) |
| [C] | Folded fixed AO blur proof coordinates without changing samples. | [b9077f0d](https://github.com/aphelion105/northlight/commit/b9077f0d51308952d0b36d5e929f65c562b96e12) |
| [C] | Reduced cloud preparation and regional water-mask work. | [53f41be4](https://github.com/aphelion105/northlight/commit/53f41be43f36e69b72fafb964dacd4726aac58c6) |
| [R] | Removed capture copies and repeated GI preparation work. | [1f7e4a87](https://github.com/aphelion105/northlight/commit/1f7e4a87ea6c966583f61fc1cd74e14ad9fbe0e1) |
| [C] | Shared local-light scissors and borrowed full shader batches. | [b54870a5](https://github.com/aphelion105/northlight/commit/b54870a5a4c08d7ebc87d43d5cff3bcdc6a2ea85) |
| [C] | Reused grid coordinates in directional and actor shadow filters. | [23f1566e](https://github.com/aphelion105/northlight/commit/23f1566ec7f094986778aa1038a071d83cbe8cd6) |
| [C] | Reused the caller state guard when drawing the settings overlay. | [e2af61fa](https://github.com/aphelion105/northlight/commit/e2af61fa7856a30b7c10f2f8dfea3782448bc7df) |
| [C] | Shared HBAO angular work and used explicit HDAO ring loops. | [e86e3cc9](https://github.com/aphelion105/northlight/commit/e86e3cc9c3dd47f7de40e924c771d8d9a72295da) |
| [C] | Recorded validated optimization scope and current grass audit contracts. | [07951eea](https://github.com/aphelion105/northlight/commit/07951eeacb9993e995def5bd73579009b43552a9) |
| [C] | Kept visible material relief stable under cache pressure. | [f4014eeb](https://github.com/aphelion105/northlight/commit/f4014eeb8ef8d363fa8c9af37c0bb6a9ff83c75b) |
| [C] | Bounded local lighting on prelit indoor surfaces. | [44850348](https://github.com/aphelion105/northlight/commit/4485034883885bcd31923112d94ffa41533362df) |
| [A] | Exposed optional AO quality through live settings and native menu. | [4482f5a6](https://github.com/aphelion105/northlight/commit/4482f5a62d127feb925d3a198145f935c7d8b492) |

### 2026-10-31

98 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Kept cloud exactness fixtures standalone and required explicit replay benchmarks. | [2a1784cd](https://github.com/aphelion105/northlight/commit/2a1784cdd96a671483be8a7f377dc121f1cfb733) |
| [C] | Preserved cloud outputs while reducing field and weather preparation. | [f6f55b80](https://github.com/aphelion105/northlight/commit/f6f55b80d6a756dfaad909c64658c53f92d770a5) |
| [C] | Reduced capture material and GI preparation with checked exact fast paths. | [20098e6c](https://github.com/aphelion105/northlight/commit/20098e6c1598a998511376e148d79c92c8c277b2) |
| [C] | Reused local-light retirement scissors and constant columns. | [ed33eaa1](https://github.com/aphelion105/northlight/commit/ed33eaa1b8fbae6d912e43f376babe2c155c1ecc) |
| [C] | Preserved shadow filters with nested tap coordinates. | [369f7359](https://github.com/aphelion105/northlight/commit/369f73590d9430845719c16b8051f48ca653cece) |
| [C] | Reused the caller state block for native settings rendering. | [36b6b7c5](https://github.com/aphelion105/northlight/commit/36b6b7c580b3c260f9ece20843433095a4c3872b) |
| [C] | Preserved AO kernels with nested ring and direction coordinates. | [b8e7fba9](https://github.com/aphelion105/northlight/commit/b8e7fba951cf5c2f7342779a9c334558e0b37b37) |
| [C] | Accepted audited grass blending in capture source contracts. | [bd34e621](https://github.com/aphelion105/northlight/commit/bd34e621294af990e152c27762da20c885d3ba6a) |
| [C] | Preserved complete point shadows across skipped model captures. | [963b06e1](https://github.com/aphelion105/northlight/commit/963b06e15d7c3187c861f391008f05a267dfc259) |
| [F] | Kept animated eye surfaces intact and tapered displacement at facial seams. | [417d831a](https://github.com/aphelion105/northlight/commit/417d831a908b7bc8236bb328e828323f407b0274) |
| [C] | Preserved complete point shadows across skipped model captures. | [01a6551a](https://github.com/aphelion105/northlight/commit/01a6551a3464315f90dcd250f53f9b3a3889312f) |
| [C] | Ran replay state correctness checks without implicit benchmarks. | [78a1f8b9](https://github.com/aphelion105/northlight/commit/78a1f8b99faeb089e25482fafc72c6c1f3243b43) |
| [C] | Documented settings HDR compatibility and the validated optimization installer. | [e096147a](https://github.com/aphelion105/northlight/commit/e096147a8bd60897410e5a981add23f991b9d7ae) |
| [C] | Lit server-spawned herbs and props with compact mesh shadows. | [6a54ec92](https://github.com/aphelion105/northlight/commit/6a54ec926d6f30fcc6bb2c1039f368258056323e) |
| [C] | **Merge** · Integrated validated indoor lighting and point shadow fixes with optimization batch. | [17573234](https://github.com/aphelion105/northlight/commit/1757323443ea95f1e45de719388a613bc3f9f0c3) |
| [C] | Kept visible material relief stable under cache pressure. | [235d5f17](https://github.com/aphelion105/northlight/commit/235d5f171ee8816c35fa585bb236f576e4834d8f) |
| [F] | Kept animated eye surfaces intact and tapered displacement at facial seams. Same lines changed as in `417d831a`. | [7d87985d](https://github.com/aphelion105/northlight/commit/7d87985db73d4877f37fc811d4d089b3b6eeb541) |
| [C] | Recorded final integrated fixes and matching installer identity. | [42ce2c31](https://github.com/aphelion105/northlight/commit/42ce2c31825b66b5dd2bcba2888a75a35697b1cd) |
| [C] | Recorded final screen effect checks and verified DLL installation. | [18329275](https://github.com/aphelion105/northlight/commit/1832927531f6599f720e14a73f60a5002d153e28) |
| [C] | Persisted generated material maps with asynchronous disk I/O. | [0d1b15a8](https://github.com/aphelion105/northlight/commit/0d1b15a8d682abacc7486d693e16b2d83b694df9) |
| [C] | Verified cyan Swamp Gas lighting and preserved unrecolored particle sources. | [794fd3b1](https://github.com/aphelion105/northlight/commit/794fd3b11978f32e19b191e9b7e4b754b131db0b) |
| [C] | **Merge** · Assembled actor AO compatibility and Telredor visibility test candidate. | [c8df03a3](https://github.com/aphelion105/northlight/commit/c8df03a3fc5aa79d554a08ea8c581ab44b9beedb) |
| [C] | Lit server-spawned herbs and props with compact mesh shadows. | [8b246f07](https://github.com/aphelion105/northlight/commit/8b246f074eb33d8c1bccb992c750f7f72a972199) |
| [C] | Verified cyan Swamp Gas lighting and preserved unrecolored particle sources. Same lines changed as in `794fd3b1`. | [8ea7b32f](https://github.com/aphelion105/northlight/commit/8ea7b32f119060eeea5ecd739791eef7082aff06) |
| [C] | Covered native emitters in world props without gameobject display rows. | [ed22e9a9](https://github.com/aphelion105/northlight/commit/ed22e9a9b7012811e2603ea1745cb93fd654b211) |
| [C] | Persisted generated material maps with asynchronous disk I/O. | [7d31ab7d](https://github.com/aphelion105/northlight/commit/7d31ab7d61ba4e92c3116e348a81c4311c823ad1) |
| [C] | Froze all-PR Telredor benchmark inputs and integration checks. | [d2152fb7](https://github.com/aphelion105/northlight/commit/d2152fb7221ac9cca17a932eeb77280520457db3) |
| [C] | Skipped offscreen point-shadow cubes and refreshed all faces on re-entry. | [f9dfbe0d](https://github.com/aphelion105/northlight/commit/f9dfbe0da2c50b0f2f920b03bb170a4edf38f417) |
| [C] | Integrated Telredor point-shadow visibility and real-cache GPU benchmark. | [c0ccc0bc](https://github.com/aphelion105/northlight/commit/c0ccc0bc1400e1c5b5553db138300b36136f2af3) |
| [C] | Recorded frozen all-PR Telredor performance evidence. | [9d8bb21c](https://github.com/aphelion105/northlight/commit/9d8bb21c852948a98469ade081bc9757425742c2) |
| [C] | Clarified local ownership of the full measurement assembly. | [f5c69e2a](https://github.com/aphelion105/northlight/commit/f5c69e2ad033654fb37e27196e70d55a13210e05) |
| [C] | Clarified local ownership of the full measurement assembly. Same lines changed as in `f5c69e2a`. | [616a241f](https://github.com/aphelion105/northlight/commit/616a241ffa4a52a1b26a217bd2a47d69e7f70b4d) |
| [C] | Kept the optional measurement assembly local. | [eae84dcf](https://github.com/aphelion105/northlight/commit/eae84dcf4bbfa07e5688f1253670f04f5a1b88b2) |
| [A] | Added linear HDR composition and output that adapts to the connected display. | [b5b0ddfb](https://github.com/aphelion105/northlight/commit/b5b0ddfb4dd3ec2fc615522a3c7fee3aaaf5862b) |
| [C] | Preserved native pixel-space UI and avoided redundant HDR color layers. | [f069c3ca](https://github.com/aphelion105/northlight/commit/f069c3ca33245a23112d49dca1a5c4bec6592292) |
| [C] | **Merge** · Integrated all-feature assembly with the linear HDR pipeline. | [9ff2cd61](https://github.com/aphelion105/northlight/commit/9ff2cd61b50cb96283ec7d45816097aca1862415) |
| [C] | Covered native emitters in world props without gameobject display rows. Same lines changed as in `ed22e9a9`. | [8ac01fbd](https://github.com/aphelion105/northlight/commit/8ac01fbd68485b9d08c1794d72d2c47c59884b51) |
| [C] | Recorded complete HDR and all-feature installer acceptance. | [08efae75](https://github.com/aphelion105/northlight/commit/08efae75c53b6febed6d009e34c24b24bd99c066) |
| [C] | Occluded HDR sun glare and eliminated redundant halo and UI passes. | [131f8c3b](https://github.com/aphelion105/northlight/commit/131f8c3bc88245c2d3ec6de19296c6efbab326f8) |
| [C] | Combined eligible HDR world and material composition with tested fallbacks. | [a08bb8ce](https://github.com/aphelion105/northlight/commit/a08bb8ce49ab326a71ff325b7d98b2bd4a3758cf) |
| [C] | Rendered native HDR alpha attenuation without compatibility layers. | [cbdb7d97](https://github.com/aphelion105/northlight/commit/cbdb7d97a1fa3f2ba6becfad7d5a4e129752684e) |
| [C] | Occluded celestial glare behind raw-depth horizon geometry. | [1ce59953](https://github.com/aphelion105/northlight/commit/1ce599530b634a4380cb8f314a7b3831d6342ae1) |
| [C] | Recorded complete installer with glare and HDR performance fixes. | [6c3e81b9](https://github.com/aphelion105/northlight/commit/6c3e81b9059c6e2652c7cf49330c0f78a6037e1e) |
| [C] | Decoded the authored solar glare shoulder once for linear HDR. | [5100b74e](https://github.com/aphelion105/northlight/commit/5100b74e1fa3165d4f23d65007aeb83bdf740619) |
| [C] | Rendered supported two-texture UI directly into HDR targets. | [a6afee88](https://github.com/aphelion105/northlight/commit/a6afee881423c530a543f0cf97c687257c0c30a6) |
| [C] | Captured linear HDR evidence and validated stationary log windows. | [8ad67840](https://github.com/aphelion105/northlight/commit/8ad67840775e68340c67eb6bc8612fd529b31eb8) |
| [C] | Avoided HDR compatibility layers for supported two-texture UI. | [76c2d0cc](https://github.com/aphelion105/northlight/commit/76c2d0cc46fa15ecc3dcd81dbe900ffb19860b12) |
| [C] | Recorded the complete HDR follow-up installer and validation identities. | [7760db9a](https://github.com/aphelion105/northlight/commit/7760db9a381c6324bb0739664bc55c7ccd155ebe) |
| [C] | Recorded the final packaged DLL client smoke test. | [fdb37ace](https://github.com/aphelion105/northlight/commit/fdb37ace7bd0bb37dfda87185502964121fe0af0) |
| [C] | Batched stable HDR quad state within each saved-state scope. | [822a1d30](https://github.com/aphelion105/northlight/commit/822a1d30d6b320f28da23d0b705d853371b742a1) |
| [C] | Reduced HDR filter reads and disabled UI blend-state inspection. | [4ff690a2](https://github.com/aphelion105/northlight/commit/4ff690a291636d7a99bb045180d89db881140c00) |
| [C] | Trimmed disabled UI blend inspection and sync verified HDR programs. | [cd8e4def](https://github.com/aphelion105/northlight/commit/cd8e4def1d0d7caaec87d7068da5f56314324218) |
| [C] | Recorded HDR optimization evidence and hardened offline fog replay controls. | [bbd1c9b5](https://github.com/aphelion105/northlight/commit/bbd1c9b5565a77d295fb84c53d971ad37ce10079) |
| [C] | Recorded complete installer and stationary HDR client evidence. | [cf2c41e1](https://github.com/aphelion105/northlight/commit/cf2c41e1d520301a625c09479e2970058034e861) |
| [C] | Replayed frozen HDR post inputs and separated frame timing evidence. | [edac930a](https://github.com/aphelion105/northlight/commit/edac930a0afef9637ded75ec492e5eaaa9e13e24) |
| [C] | Precomputed HDR shoulder coefficients and specialized bloom extraction. | [116014de](https://github.com/aphelion105/northlight/commit/116014de4b1191e248def48f4dc89474c6ab7407) |
| [C] | Attributed HDR CPU work and validated native MSAA presentation. | [9aa3f77f](https://github.com/aphelion105/northlight/commit/9aa3f77fbd400759d44dc83a5c68ba6d050e752b) |
| [F] | Corrected alternate HDR veil transfer and recorded fresh client evidence. | [80f322d0](https://github.com/aphelion105/northlight/commit/80f322d0c48a592207ceca37388f8a4ff9534813) |
| [C] | Recorded the complete Windows installer and current acceptance limits. | [1b3677a2](https://github.com/aphelion105/northlight/commit/1b3677a259e8a88d79271f1d98ecc734f3139cc5) |
| [C] | Recorded final installed package session and regression evidence. | [dcff3a42](https://github.com/aphelion105/northlight/commit/dcff3a42196435edb707f44fa09ba98cc5d6fb4f) |
| [C] | Guarded SDR transfer precision and recorded rejected HDR experiments. | [eb53297e](https://github.com/aphelion105/northlight/commit/eb53297e1bc1d33a5a1011a88cb20fb38660612e) |
| [C] | Finished world composition before scalable UI backgrounds. | [e40da109](https://github.com/aphelion105/northlight/commit/e40da1096077baa8f787bc9917b6959c45b69054) |
| [C] | Initialized linear HDR sky before celestial visibility decisions. | [82a644ae](https://github.com/aphelion105/northlight/commit/82a644ae055c28294eebd352315bb95774df9540) |
| [C] | Recorded complete installer with accepted UI and sky corrections. | [9ea85302](https://github.com/aphelion105/northlight/commit/9ea85302e3444378a9f7dcda6b754c88d06892d8) |
| [C] | Recognized scalable UI backgrounds before presentation conversion. | [97932d19](https://github.com/aphelion105/northlight/commit/97932d199300a5613e62b03ed269daafdc7e59e5) |
| [C] | Kept point shadows visible during world mesh upload handoffs. | [394d0f96](https://github.com/aphelion105/northlight/commit/394d0f96f89dac514a1dfaaf1e75a95b4434fb6c) |
| [C] | Kept point shadows visible during world mesh upload handoffs. Same lines changed as in `394d0f96`. | [9ceba971](https://github.com/aphelion105/northlight/commit/9ceba971112f23ba82f322acf04b3fe594cde62f) |
| [C] | Preserved floating name masks across HDR font shader variants. | [66d0e6ed](https://github.com/aphelion105/northlight/commit/66d0e6ed5c454ada744d7f2afb21d8d1d08c3f16) |
| [C] | Preserved floating name masks across HDR font shader variants. Same lines changed as in `66d0e6ed`. | [82e2075d](https://github.com/aphelion105/northlight/commit/82e2075d909d150a09cd9a9f1f1fd45e5e382574) |
| [C] | Synchronized displaced crystal reflection layers. | [43867d8d](https://github.com/aphelion105/northlight/commit/43867d8d2db798e58852120dd653feab3c1cca42) |
| [C] | Synchronized displaced crystal reflection layers. Same lines changed as in `43867d8d`. | [0761e741](https://github.com/aphelion105/northlight/commit/0761e7418b2b398d18f729beedf5cdb92e7f3283) |
| [F] | Stabilized grass shadow projection during camera movement. | [d0ab1696](https://github.com/aphelion105/northlight/commit/d0ab1696f6a5d0c96c5a1af70aa8796fa25e82a4) |
| [F] | Stabilized grass shadow projection during camera movement. Same lines changed as in `d0ab1696`. | [a799cbe2](https://github.com/aphelion105/northlight/commit/a799cbe2405464e6f6858878ae6914b5a3421682) |
| [F] | Stabilized material relief lighting during camera movement. | [ed019285](https://github.com/aphelion105/northlight/commit/ed019285a0a2cdf9347f9f46b425aea87408d6dd) |
| [C] | Synchronized displaced crystal reflection layers. | [27f6b1f6](https://github.com/aphelion105/northlight/commit/27f6b1f6ec0f5d95dc734c89a215b4a80c050747) |
| [F] | Stabilized grass shadow projection during camera movement. | [6cd7b1cd](https://github.com/aphelion105/northlight/commit/6cd7b1cd81b6dffbc14e2ef01021a667d195b9b0) |
| [F] | Stabilized material relief lighting during camera movement. | [689b644d](https://github.com/aphelion105/northlight/commit/689b644d6be27c3422533947bfaf4b29151baf1b) |
| [F] | Stabilized material relief lighting during camera movement. | [41050ccc](https://github.com/aphelion105/northlight/commit/41050ccc54caca54e9ea51a3cf2333127aec1ff9) |
| [C] | Kept fixture shadows and attached world lights to animated model parts. | [6329142d](https://github.com/aphelion105/northlight/commit/6329142d1a7ff428350566af90fb566601e34233) |
| [C] | Kept fixture shadows and attached world lights to animated model parts. Same lines changed as in `6329142d`. | [870f259f](https://github.com/aphelion105/northlight/commit/870f259f425949929291ebe9f042d9ae6c337020) |
| [C] | Used native skinned normals for character shadow receivers. | [a1df78ff](https://github.com/aphelion105/northlight/commit/a1df78ff9845f0fd9db8e81cf817c5f1b79e4909) |
| [C] | Preserved small rigid fixture shadows at character triangle thresholds. | [85648fdd](https://github.com/aphelion105/northlight/commit/85648fdd69c8fea32f41f3ec9209f4285c710a70) |
| [C] | Kept fixture shadows and attached world lights to animated model parts. | [233bf239](https://github.com/aphelion105/northlight/commit/233bf23981db522d803705e95df1c4b86e967e0d) |
| [C] | Used native skinned normals for character shadow receivers. | [65805225](https://github.com/aphelion105/northlight/commit/658052251766db95e74b10e6d5ccd2551bf1da6b) |
| [C] | Used native skinned normals for character shadow receivers. | [81279572](https://github.com/aphelion105/northlight/commit/812795727acbccdad5870f0b670aa2ea4546381f) |
| [C] | **Merge** · Synchronized complete PR assembly and registered final regression checks. | [5359962a](https://github.com/aphelion105/northlight/commit/5359962a79e4e79574bf2683a67a89095b48d88b) |
| [C] | Recorded complete Windows installer .11 and final regression results. | [ab07e8e0](https://github.com/aphelion105/northlight/commit/ab07e8e06818a93d660cccea30049ea35033b313) |
| [C] | Reused current world caches and preserved saved instance selections. | [32e84d95](https://github.com/aphelion105/northlight/commit/32e84d95694bdbf68f22e49e1c2ca5c0cb131c2d) |
| [C] | Recognized generated art archives and retained compatible cached geometry. | [0da2256e](https://github.com/aphelion105/northlight/commit/0da2256e06376b29f6ed896fdee0a657c0919af6) |
| [A] | Added support for Unicode game paths to installer and renderer file operations. | [8dc3e67d](https://github.com/aphelion105/northlight/commit/8dc3e67d600c73d98d6bba1ac7851fefb52e4f22) |
| [C] | Displayed the source revision and build date in the Diagnostics panel. | [b1f27997](https://github.com/aphelion105/northlight/commit/b1f27997c1edc15ba4ba1f181a052730fd44f1a6) |
| [C] | Reused current world caches and preserved saved instance selections. | [b3d5b02c](https://github.com/aphelion105/northlight/commit/b3d5b02c240983228413928832f3d228f75fcd24) |
| [C] | Recognized generated art archives and retained compatible cached geometry. | [f039e258](https://github.com/aphelion105/northlight/commit/f039e2589da651c49069b7cd717fe57a2465e8e0) |
| [A] | Added support for Unicode paths in the installer and renderer. | [781097f9](https://github.com/aphelion105/northlight/commit/781097f927be98859c9436e03cdf1f35147e33b9) |
| [C] | Displayed the source revision and build date in the Diagnostics panel. | [58fe274d](https://github.com/aphelion105/northlight/commit/58fe274dd2abeedf92be30cc2fc4bfa12733f973) |
| [R] | Removed redundant HDR and fog work and added ASSAO quality variants. | [84f9db2a](https://github.com/aphelion105/northlight/commit/84f9db2ac49eb772773692bcb9ad3bfd9df6464b) |
| [A] | Added fixed-quality ASSAO and skipped discarded fallback bloom reads. | [1c52bf5f](https://github.com/aphelion105/northlight/commit/1c52bf5f589e5d43cd0ce1e49611412e6ab1e29c) |
| [C] | Skipped empty fog passes while preserving temporal history. | [f2668913](https://github.com/aphelion105/northlight/commit/f266891348b2f3d3bc583c038c3e97568232c30d) |

## November 2026

### 2026-11-01

42 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Bounded skinned displacement by local feature size. | [d709bf71](https://github.com/aphelion105/northlight/commit/d709bf7159b2089c4b790ab9f203c9f519a00f6e) |
| [C] | Bounded skinned displacement by local feature size. Same lines changed as in `d709bf71`. | [22a1ae56](https://github.com/aphelion105/northlight/commit/22a1ae565c00bbc6ab3e6f82cb5945851612a8a3) |
| [C] | Bounded skinned displacement by local feature size. Same lines changed as in `d709bf71`. | [6acd63e3](https://github.com/aphelion105/northlight/commit/6acd63e3f323fc54ae7a36339841ebe794437789) |
| [A] | Added lens weather effects, controls and standalone lab. | [a24ee60d](https://github.com/aphelion105/northlight/commit/a24ee60de842ab84f88b37870e19dfda07ab8ce3) |
| [C] | Recorded verified Windows installer and publication audit. | [3fcc6a7a](https://github.com/aphelion105/northlight/commit/3fcc6a7a11412fe12c103e41c6ebc1419a6d18a9) |
| [C] | Kept local shadows visible and smoothed bounded source handoffs. | [df31dabe](https://github.com/aphelion105/northlight/commit/df31dabe35a8a5c01737e1420c39eb7c4f835a7c) |
| [C] | Updated shadow help to compare limits of 16, 32, 64 and 128 local lights. | [a232d34e](https://github.com/aphelion105/northlight/commit/a232d34e2953dc8a4770a42741c537e6301c41f7) |
| [C] | Kept local shadows visible and smoothed bounded source handoffs. | [3e7545cb](https://github.com/aphelion105/northlight/commit/3e7545cbc66fb758dbee4f6fd717a3010adec9ab) |
| [C] | Recorded complete installer with visible shadow source handoffs. | [8d619c36](https://github.com/aphelion105/northlight/commit/8d619c36de608bd8ee8a887b3abcdbdcfd3a5c90) |
| [C] | Clamped legacy shader outputs before HDR sky blending. | [914d84c4](https://github.com/aphelion105/northlight/commit/914d84c444c37580de192b927c4f67573fdb268b) |
| [C] | Kept weather effects active across camera angles. | [d70e8761](https://github.com/aphelion105/northlight/commit/d70e876165445b09a7415566a46cda0674745f1b) |
| [C] | Reduced AO rotation artifacts and added GPU visual regression lab. | [418c39ce](https://github.com/aphelion105/northlight/commit/418c39ce6b6ad14eb8bea5b78a70b10fb913c55d) |
| [C] | Reduced AO rotation artifacts and added GPU visual regression lab. | [d85f58de](https://github.com/aphelion105/northlight/commit/d85f58de8d7eea64f5de67abdc4d2d5e55f1a56d) |
| [C] | Allowed configuring local light shadow distance. | [cc4c7b58](https://github.com/aphelion105/northlight/commit/cc4c7b58f220d9780757ea304b901c08ee3d11e9) |
| [C] | Allowed configuring local light shadow distance. | [e243fd75](https://github.com/aphelion105/northlight/commit/e243fd75fddbac9a6453c3f08601e1caad0bb004) |
| [C] | Expanded shadow range settings with editable default and zone catalog. | [ab9db440](https://github.com/aphelion105/northlight/commit/ab9db440d410a55ccb0bdc0c8c8e699614275351) |
| [C] | Kept rigid M2 portal overlays aligned with displaced geometry. | [779d935a](https://github.com/aphelion105/northlight/commit/779d935ab6a0892630adcd53564396f04d985c58) |
| [C] | Kept rigid M2 portal overlays aligned with displaced geometry. Same lines changed as in `779d935a`. | [43621292](https://github.com/aphelion105/northlight/commit/43621292b7e0e8be23a6a9125e85bc1a7def47e2) |
| [C] | Kept rigid M2 portal overlays aligned with displaced geometry. | [cac830f5](https://github.com/aphelion105/northlight/commit/cac830f563837cff66d35564956a8ff73af7be03) |
| [C] | Preserved crystal overlay provenance across buffer rewrites. | [174d16be](https://github.com/aphelion105/northlight/commit/174d16be2ef7ace3cfffb1379ab7af2ee9d1e372) |
| [C] | Preserved crystal overlay provenance across buffer rewrites. | [85792c0d](https://github.com/aphelion105/northlight/commit/85792c0d06edd5312229e71bb3cd9cbee97e9405) |
| [C] | Kept M2 character effects aligned with displaced surfaces. | [536559bd](https://github.com/aphelion105/northlight/commit/536559bdc9ff8e2db3eb17c8c96ee6970fbb9087) |
| [C] | Kept M2 character effects aligned with displaced surfaces. | [bb379871](https://github.com/aphelion105/northlight/commit/bb3798714b93916471918575c5694e045cd765f9) |
| [C] | Kept M2 character effects aligned with displaced surfaces. | [14030c53](https://github.com/aphelion105/northlight/commit/14030c53930a4b795408ff669cbb668b2b871abd) |
| [C] | Recognized extra-light actor shaders in shadow capture. | [5ab0ce3b](https://github.com/aphelion105/northlight/commit/5ab0ce3b50ea35c2d64974a0e6a3970fd9ab8963) |
| [C] | Recognized extra-light actor shaders in shadow capture. Same lines changed as in `5ab0ce3b`. | [b1c3de47](https://github.com/aphelion105/northlight/commit/b1c3de47270047d2e1185869a8343bcdf3deb7a1) |
| [C] | Recognized extra-light actor shaders in shadow capture. Same lines changed as in `5ab0ce3b`. | [ba7b7a60](https://github.com/aphelion105/northlight/commit/ba7b7a606acdcc8a093c6e29427585b2a64a8d23) |
| [C] | Preserved HDR headroom for proven additive particles. | [9d94bb16](https://github.com/aphelion105/northlight/commit/9d94bb167ebe5f963c77180fb681694e332d53c9) |
| [C] | Bounded crowd shadow preparation and shared point-shadow scratch resources. | [73b43b94](https://github.com/aphelion105/northlight/commit/73b43b946965fb77efa581cb80fc0d5999156cb9) |
| [C] | Bounded crowd shadow preparation and shared point-shadow scratch resources. | [fba446d1](https://github.com/aphelion105/northlight/commit/fba446d150074005d41a66313f14b0356d7670d0) |
| [A] | Added optional contact-hardening filters for sunlight and local shadows. | [8bdaaed6](https://github.com/aphelion105/northlight/commit/8bdaaed6872f8357a47b273a749352344171c219) |
| [C] | Recorded verified Windows installer 20261101.4 and publication scope. | [60d3614e](https://github.com/aphelion105/northlight/commit/60d3614e47b6f9d863741d01e3c2f4f4af596da5) |
| [C] | Recorded complete tested source snapshot for installer 20261101.4. | [e390e72e](https://github.com/aphelion105/northlight/commit/e390e72e8cbcc187c4448eeaf80fdfcffd62b8ea) |
| [C] | **Merge** · Reconciled tested local source with the complete published PR assembly. | [d459998e](https://github.com/aphelion105/northlight/commit/d459998e5530d1768019347f244f3cbe441709b0) |
| [C] | Recorded independent shadow preparation and cube-reuse validation. | [4b1fd907](https://github.com/aphelion105/northlight/commit/4b1fd9072dd62edac335f3815c317a69e67e34a4) |
| [C] | Kept moving near-shadow casters current across environment intervals. | [95e0492a](https://github.com/aphelion105/northlight/commit/95e0492a9e610e7a423e82c1f6b852f90e53d137) |
| [C] | Sped cold shadow bounds and material poses and accounted EVENT budget waits. | [d0b3dbed](https://github.com/aphelion105/northlight/commit/d0b3dbedb5f695d7e2bd356d315f76497217515f) |
| [C] | Recorded validated Windows installer 20261101.5. | [01b3063a](https://github.com/aphelion105/northlight/commit/01b3063ae74d073ea59ac2a55cbb4249a4f4c0b5) |
| [C] | Reduced world-transformed pose and exhausted-build CPU work. | [7e3fa4ff](https://github.com/aphelion105/northlight/commit/7e3fa4ffde360abedd8f057bcb07a846696853cc) |
| [C] | Recorded captured-log findings and validated installer 20261101.6. | [93fd5436](https://github.com/aphelion105/northlight/commit/93fd54364e1abfc178fdefef17b8cc0b216810e9) |
| [F] | Fixed HDR scene boundaries and optimized material subdivision. | [f18939ec](https://github.com/aphelion105/northlight/commit/f18939ec0c49bfd34095416e85f390f1d5ac39c6) |
| [C] | Recorded validated installer 20261101.7. | [5718196b](https://github.com/aphelion105/northlight/commit/5718196b9326930b04c599e0b639c90d920f4c85) |

### 2026-11-02

14 commits, including 3 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Optimized Telredor material capture, shadow reuse and replay uploads. | [f7933d49](https://github.com/aphelion105/northlight/commit/f7933d49228ef81279593107d45cc144a5dece70) |
| [C] | Batched single-sample model captures and trimmed tracked snapshot metadata. | [6a7f0785](https://github.com/aphelion105/northlight/commit/6a7f0785c659f70c01657e3b82a937afc3a35f1c) |
| [C] | Recorded verified Telredor installer 20261102.1. | [f332f86a](https://github.com/aphelion105/northlight/commit/f332f86a277ddf529c0e528a3cb4dd8f79d2c144) |
| [C] | Skipped device state setup for fully reused point-shadow cubes. | [eea8a227](https://github.com/aphelion105/northlight/commit/eea8a227aa40c055fcb394ce62bde13e4714dd5f) |
| [C] | Reduced frame profiling, HDR and terrain overhead without quality cuts. | [b50e54b2](https://github.com/aphelion105/northlight/commit/b50e54b2aa0c9d4fbc99edc863ecd1a87de4b8ba) |
| [F] | Fixed ambient lighting beyond resident GI probes. | [8366460d](https://github.com/aphelion105/northlight/commit/8366460d10b77a6fe4448d9139d62e6cd4c04355) |
| [C] | **Merge** · Published complete integrated optimizations to related review branches. | [19ba2a95](https://github.com/aphelion105/northlight/commit/19ba2a959ede50e05d58c2349be6c2085a4e840c) |
| [F] | Fixed replay GPU admission under fragmented address space. | [e549817f](https://github.com/aphelion105/northlight/commit/e549817f62f79ba17e108205eb3dbbd0098a88ad) |
| [C] | Avoided ineffective repeat trims under stable fragmentation. | [66fa8d89](https://github.com/aphelion105/northlight/commit/66fa8d897804915f90ea53a8a1c2f84b5c89d03e) |
| [C] | Reduced material CPU overhead and finalized validated renderer build. | [ac88b7f8](https://github.com/aphelion105/northlight/commit/ac88b7f8c6d30fe24e45c1e0314c7c98b194a93b) |
| [C] | **Merge** · Integrated complete material optimizations with memory guard QA fixes. | [f4750cde](https://github.com/aphelion105/northlight/commit/f4750cde8b1ffc227f08ee00155d382732bf9fb3) |
| [C] | Translated performance reports and comparison viewer into English. | [533ef482](https://github.com/aphelion105/northlight/commit/533ef482f8a49f42a46506dd612162418d6d5f99) |
| [C] | **Merge** · Included English publication reports in the combined installer branch. | [e1f5f601](https://github.com/aphelion105/northlight/commit/e1f5f601e1158dc9e3b91ce94c2b93c459386720) |
| [C] | Recorded complete combined installer .8 and validation. | [f2edbdfe](https://github.com/aphelion105/northlight/commit/f2edbdfeb228c352b333bb3240e18ca694526c91) |

### 2026-11-03

12 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Streamlined renderer preparation and bounded BLP mip loops. | [445c1637](https://github.com/aphelion105/northlight/commit/445c1637010b23be77b269dcbca4686753ba6bfe) |
| [C] | Validated forty CPU and forty GPU renderer optimizations offline. | [c4eb05c2](https://github.com/aphelion105/northlight/commit/c4eb05c2b2d9768074fd179887489165d3fb1939) |
| [F] | Validated custom pack inputs without rewriting client archives. | [03925250](https://github.com/aphelion105/northlight/commit/039252509610f35019fdbad4a82c1e4a509c4fe4) |
| [C] | Paused inactive pipeline work and streamlined proxy classification. | [74f6abc0](https://github.com/aphelion105/northlight/commit/74f6abc08a9d7d4f2658269ab63a5c5622ba4236) |
| [C] | Unified F11 and F10 pipeline bypass for Windows 0.3.217. | [25db9c6f](https://github.com/aphelion105/northlight/commit/25db9c6fa641f0b51f7af8b8427b7fd3bdbe97f3) |
| [F] | Updated emitters for modified assets and added shadows to sky lightning. | [3e8d8cb3](https://github.com/aphelion105/northlight/commit/3e8d8cb39d36418a49e7ca3ff5315ada146ffde9) |
| [F] | Resumed native world rendering after an early HDR UI boundary. | [b1178ae9](https://github.com/aphelion105/northlight/commit/b1178ae9734f9b19e710c37c6ca46156caeb7fdd) |
| [F] | Respected transparent coverage during effect composition. | [364b906e](https://github.com/aphelion105/northlight/commit/364b906ea9cea215ad7e3c2bcce9e89916fdd1f6) |
| [F] | Retained animated native lights beyond early draw budgets. | [8a6debb0](https://github.com/aphelion105/northlight/commit/8a6debb0a8926f49f022670413e65b65d51014b6) |
| [F] | Composed celestial discs behind native sky clouds. | [b95c2a8f](https://github.com/aphelion105/northlight/commit/b95c2a8f6ff91e2a867fdbca4f9d01276f26ab80) |
| [F] | Kept scene lamps independent of native draw visibility. | [5b6e1680](https://github.com/aphelion105/northlight/commit/5b6e16807013b3c9911e8d75c339866cbbe2f717) |
| [F] | Preserved fixture shadows while releasing enclosed point lights. | [72d0b669](https://github.com/aphelion105/northlight/commit/72d0b669828538b07356e2aeac0cabe43670ca6e) |

### 2026-11-04

37 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Updated moving and attached lights without model draws. | [4c78fd65](https://github.com/aphelion105/northlight/commit/4c78fd65fdf2d5327c32c4db97e739b956cd1f42) |
| [F] | Repaired shadow guard audits without weakening coverage. | [a5e655d9](https://github.com/aphelion105/northlight/commit/a5e655d9e1d7ec11fad04a5a0e0296e8341577a4) |
| [F] | Preserved world transparency and bounded native M2 lights. | [f24adeeb](https://github.com/aphelion105/northlight/commit/f24adeeb343e0cf39f60fa64a2e055001c88939f) |
| [C] | Guarded against stale lamp geometry and replayed HDR shadow captures. | [a4335835](https://github.com/aphelion105/northlight/commit/a4335835b8dff405fd6560afa803254dea8a3057) |
| [F] | Completed sky composition and bounded material replay. | [3f24365d](https://github.com/aphelion105/northlight/commit/3f24365d3babac31cb085014342055088649ba74) |
| [C] | Preserved the offline animated lightning stand. | [b0b2fa36](https://github.com/aphelion105/northlight/commit/b0b2fa36fbbcccc226bfee8557e9b37eb8d16f8a) |
| [C] | **Merge** · Retained portal integration history with later receiver fixes. | [c56db7ff](https://github.com/aphelion105/northlight/commit/c56db7ff89b7b1f217f3bdcb417c159af0143735) |
| [C] | **Merge** · Included sky composition history and preserved regression fixes. | [9e4dd91e](https://github.com/aphelion105/northlight/commit/9e4dd91e4ba2ce0ebb9f217d65f0b98ffa081d6b) |
| [C] | Proved distant model capture rejection against visible GPU controls. | [f31f35cf](https://github.com/aphelion105/northlight/commit/f31f35cf3e0f61c31cb421a35b8f7eb0f01406d7) |
| [F] | Restored static directional shadow transitions. | [155ae2f7](https://github.com/aphelion105/northlight/commit/155ae2f7926b2243dbcac3b850f5e499def4789d) |
| [C] | **Merge** · Restored directional shadow transitions in complete integration. | [65557da5](https://github.com/aphelion105/northlight/commit/65557da58c612457beeb31fa77651f1bba5d399d) |
| [C] | Recorded complete integration coverage and final validation. | [d349313d](https://github.com/aphelion105/northlight/commit/d349313d4a7bbbbdf271911e2213d2e5563c02b0) |
| [F] | Restored calibrated equipment light energy. | [4b3af8eb](https://github.com/aphelion105/northlight/commit/4b3af8eb34cdcdffe77203eafddb0a53cb124653) |
| [C] | Recognized declared sky clones in art-layer audit. | [802950e9](https://github.com/aphelion105/northlight/commit/802950e99a8a8279ddaf3f8d1d1ca00887549091) |
| [C] | Audited city lamp shadows with weighted character GPU controls. | [59ccf16b](https://github.com/aphelion105/northlight/commit/59ccf16b81e07a35babf39280725e5656174ce4a) |
| [C] | Recorded complete Windows installer and package acceptance. | [6c6f525c](https://github.com/aphelion105/northlight/commit/6c6f525c84cca6c97abaa242fbba4b6b0e0d666a) |
| [F] | Initialized bundled StormLib before art ownership checks. | [48d16888](https://github.com/aphelion105/northlight/commit/48d16888ec18ff3496ded753cd6b13cd8060ce13) |
| [C] | Recorded corrected installer ownership and clean environment acceptance. | [b87c15d2](https://github.com/aphelion105/northlight/commit/b87c15d29dfe85037b8baef416238db46227e592) |
| [F] | Restored city lamp shadows with versioned world caches. | [3a9a8172](https://github.com/aphelion105/northlight/commit/3a9a817274084b4ed5ec0555eeb5e8b9b3fc5795) |
| [C] | Recorded complete city lamp installer acceptance. | [4f7f490d](https://github.com/aphelion105/northlight/commit/4f7f490dec13237a970d5f31be447913ea8232ca) |
| [C] | **Merge** · Merged all open topic PR histories into the complete renderer integration. | [ace81c1c](https://github.com/aphelion105/northlight/commit/ace81c1c46a72dac2b57b03744a2bbb96b11af5d) |
| [C] | Mapped all open PRs to the preserved integration history. | [f5268427](https://github.com/aphelion105/northlight/commit/f5268427c9b8d7cb05c3579495d06010c1f07576) |
| [C] | Stored the PR consolidation report as UTF-8. | [1b49fad9](https://github.com/aphelion105/northlight/commit/1b49fad90afa1c568676842f0784db6a6500c369) |
| [F] | Fixed integrated replay budgets and restored strict PR validation. | [ffa25b43](https://github.com/aphelion105/northlight/commit/ffa25b4399bfc86970a52aebfe0481d1d8edfe35) |
| [C] | Guarded placed lamp ownership during camera motion. | [85b9c0ac](https://github.com/aphelion105/northlight/commit/85b9c0ac2321ec6647c0e73b11138a4f9f51a218) |
| [C] | Preserved additive spells and authored prelit WMO lighting. | [6c746ad8](https://github.com/aphelion105/northlight/commit/6c746ad89a06e7205a224286092275e99554da4e) |
| [C] | Preserved native ambient and recovered bounded geometry under address pressure. | [84689f19](https://github.com/aphelion105/northlight/commit/84689f198f00b7408dbded8a6a852d3d163f4720) |
| [C] | Documented complete Windows installer 20261104.4 acceptance. | [861a3114](https://github.com/aphelion105/northlight/commit/861a311410cbc3171b16ae739dddaf733e286182) |
| [C] | Explained all F11 effect and advanced settings. | [192fd28f](https://github.com/aphelion105/northlight/commit/192fd28fd96dd27b2a6a815edd27e73a6773ee10) |
| [C] | Recorded verified Windows installer with complete F11 help. | [811b5d22](https://github.com/aphelion105/northlight/commit/811b5d2229024b13f926b2742f259942a951341c) |
| [F] | Fixed emissive lamp atmosphere and HDR headroom and trimmed transparent fallback work. | [4c96bfb7](https://github.com/aphelion105/northlight/commit/4c96bfb7adca99a9aadfd147bec9acb0a15bddf2) |
| [F] | Prevented redundant window-size resets and preserved texture caches. | [9ed294b0](https://github.com/aphelion105/northlight/commit/9ed294b01d066d3e03541a787210db781cd544bb) |
| [C] | Documented verified Windows installer 20261104.7. | [07c3865a](https://github.com/aphelion105/northlight/commit/07c3865a1604946855b2b92a4a1b7848f5b26e3c) |
| [C] | Avoided full-screen HDR water passes and unused terrain capture. | [92568817](https://github.com/aphelion105/northlight/commit/925688172c0253f768b085e16041ffb26254c524) |
| [C] | Documented verified Windows installer 20261104.8. | [06dc66ae](https://github.com/aphelion105/northlight/commit/06dc66aef2d6797a95e161cd976bf119271ef962) |
| [C] | Preserved native WMO lighting across displacement subdivision. | [f275e749](https://github.com/aphelion105/northlight/commit/f275e749415dd59b4a291ee9a29d70f8999cd1a4) |
| [C] | Documented verified Windows installer 20261105.1. | [4b9616de](https://github.com/aphelion105/northlight/commit/4b9616de692c77409deb80f34383d97b6d9fb99b) |

### 2026-11-05

1 commit · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Protected Lexara text in SDR and hid late native blobs. | [8e8accef](https://github.com/aphelion105/northlight/commit/8e8accef34263ef98be950ad1b7b93ee5f3f22a7) |

### 2026-11-06

1 commit · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reduced rotation stalls, optimized CPU capture and repaired native lamp shadows. | [759f1efc](https://github.com/aphelion105/northlight/commit/759f1efc90a43dd7c33e433bdfd492fa39cdeb8b) |

### 2026-11-08

1 commit · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Improved renderer throughput, local shadows and DXVK1 capture batching. | [211dd284](https://github.com/aphelion105/northlight/commit/211dd2848b34e9012e62b8eb4a00b8023eec09ef) |

### 2026-11-09

10 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Completed Telredor optimizations, performance HUD and native shadow alpha. | [34891add](https://github.com/aphelion105/northlight/commit/34891add9c17f57630eea70846d5a607e78449a3) |
| [C] | Reduced unused shadow capture and cold rigid bounds work. | [24ecb9c4](https://github.com/aphelion105/northlight/commit/24ecb9c44e5a78fda26adf850be28bb613158e73) |
| [C] | Culled requested cube faces and skipped empty-static point unions. | [489c30a0](https://github.com/aphelion105/northlight/commit/489c30a054946838986c51351b456e8d759d804c) |
| [C] | Reused point cube storage and prepared combined culling. | [814a816d](https://github.com/aphelion105/northlight/commit/814a816d0a01510778285d97609b7245c6c0bdee) |
| [C] | Fused point PCSS visibility and lighting into one pass. | [79c88ca5](https://github.com/aphelion105/northlight/commit/79c88ca5448658aa73154fa94486d429f09a2562) |
| [C] | Kept explicit terrain shadow suppression after the composite. | [23fd1d95](https://github.com/aphelion105/northlight/commit/23fd1d957addf5ff4f3a4848340c78e4d507570b) |
| [C] | Preserved HDR rain over the owned sky. | [88736d7b](https://github.com/aphelion105/northlight/commit/88736d7b29df66aa83c35dfe934674557d9d5589) |
| [C] | Kept floating name colors in the native HDR draw. | [e9728f0c](https://github.com/aphelion105/northlight/commit/e9728f0cefba6291a266136b9bf7a3a27a6b53fa) |
| [C] | Retained native normal MRT across blended depth writers. | [dc2831c1](https://github.com/aphelion105/northlight/commit/dc2831c14d97f9dd738112a8caa23bfd0ddcc1b5) |
| [C] | Kept native normal MRT linear during sRGB colour writes. | [8a90f400](https://github.com/aphelion105/northlight/commit/8a90f4005b20b6d737d737d5aa46f37244c0ecdf) |

### 2026-11-10

34 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Merged cached point shadow faces during caster rendering. | [3e1ad198](https://github.com/aphelion105/northlight/commit/3e1ad198f7b7790a02bc26f0bf46e37fe9adc72a) |
| [C] | Shared unshadowed lighting and GI work in one pass. | [e146ffa2](https://github.com/aphelion105/northlight/commit/e146ffa2ff559f97f165d5880ce5c905932c371e) |
| [C] | Reused same-draw model snapshots for shadow capture. | [c6e434bc](https://github.com/aphelion105/northlight/commit/c6e434bc876f9aa557c27d53ecf636a8ce3fc833) |
| [C] | Batched model capture state and specialized dry AO filtering. | [1dccf33f](https://github.com/aphelion105/northlight/commit/1dccf33fb804a21fd793c6fa831c138a385e3d4b) |
| [C] | Reduced point-shadow culling guard overhead. | [b261aaf5](https://github.com/aphelion105/northlight/commit/b261aaf556efd3cd7dfcfc3267f9698ce3da3359) |
| [C] | Reused retired lighting history for fog scratch. | [5b7cd29c](https://github.com/aphelion105/northlight/commit/5b7cd29ce7bff8e5c6ffb415feec097f207418ba) |
| [C] | Shared weather batch state restoration. | [227279c8](https://github.com/aphelion105/northlight/commit/227279c8d0c2fe6a4cf406f0911b7e3dfe7f96d8) |
| [C] | Unified fullscreen geometry and fixed native water mask decoding. | [400a0280](https://github.com/aphelion105/northlight/commit/400a0280d3f8c734ddf0a5ca8ed685532b44973c) |
| [C] | Batched point-light state and compared published release performance. | [cf3e5dc7](https://github.com/aphelion105/northlight/commit/cf3e5dc7a06fd8fad93175792aba9101f90b289b) |
| [C] | Timed only cold model-normal bounds scans. | [2d97abd9](https://github.com/aphelion105/northlight/commit/2d97abd9c5134d980014e7ce61308a405c066db5) |
| [C] | Trimmed point-shadow preparation and batched lighting diagnostics. | [dab43d38](https://github.com/aphelion105/northlight/commit/dab43d387ff6e8a8f58a609aeb0d20996d41cf8d) |
| [R] | Eliminated duplicate normal replay and repeated pending material work. | [cb1ac709](https://github.com/aphelion105/northlight/commit/cb1ac709d8f1c599a73199c936369a044642f85a) |
| [C] | Retained depth batches and MRT across depth-preserving draws. | [f7441652](https://github.com/aphelion105/northlight/commit/f7441652d684b1f79c34ad330745404f626c34c0) |
| [C] | Skipped unused opaque shadow material capture. | [d24ec9ab](https://github.com/aphelion105/northlight/commit/d24ec9ab3794a12200e148c237fe582f5a852215) |
| [C] | Reduced pose dispatch clocks and diagnostic formatting. | [7ebaecdd](https://github.com/aphelion105/northlight/commit/7ebaecddaacbcc9d1a2f3746e02382decaa4e32e) |
| [C] | Skipped unused lighting for optional AO composition. | [de82e996](https://github.com/aphelion105/northlight/commit/de82e996450fc4b45dcb5cb72d117d8fbb81201d) |
| [C] | Derived frame consumers and allocated world resources on demand. | [d1198008](https://github.com/aphelion105/northlight/commit/d119800813aa40acbb4273639aab9ffa3a679b26) |
| [C] | Bounded normal generation and reused proven native state. | [69956c30](https://github.com/aphelion105/northlight/commit/69956c306cedcf10de9a4c4ff55461bb272d50cd) |
| [C] | Sampled native draw scopes and supported optimized symbols. | [2cbbb3aa](https://github.com/aphelion105/northlight/commit/2cbbb3aa84642d9caada915884889ae83f5fc7c0) |
| [C] | Avoided identity-axis composition in skin bounds. | [584d1147](https://github.com/aphelion105/northlight/commit/584d1147acaa4b6225ea456681a0222da4696e50) |
| [C] | Deferred repeated fixed-pixel MRT refusals. | [95937ee3](https://github.com/aphelion105/northlight/commit/95937ee3920f5b34311fb6fa37839713a32c0b63) |
| [C] | Skipped removal smoothing without shadows. | [a9879bae](https://github.com/aphelion105/northlight/commit/a9879baeffc48faeb9033b3677808695e86d07d9) |
| [C] | Shared checked state restoration for normal replay. | [016e2804](https://github.com/aphelion105/northlight/commit/016e2804c9b76454801e4423a6501092a37291da) |
| [C] | Trimmed redundant capture constant backups. | [a7879559](https://github.com/aphelion105/northlight/commit/a787955943bc134b795de94669958512814ec716) |
| [C] | Prepared replay bounds only for active shadow consumers. | [7511f3ec](https://github.com/aphelion105/northlight/commit/7511f3ec98a8b7cf749d9b8aad961b5f3541b4c0) |
| [C] | Reused word-wise content keys for GI texture hashing. | [045f0d16](https://github.com/aphelion105/northlight/commit/045f0d166c0b0b95e705632d08597f5f90a90aa8) |
| [C] | Matched AO blur specialization in performance comparisons. | [a4a6f7e4](https://github.com/aphelion105/northlight/commit/a4a6f7e47e23a458e5c3a5f87c5038418113da07) |
| [C] | Skipped unused neutral AO clears in folded HDR frames. | [1816a303](https://github.com/aphelion105/northlight/commit/1816a3037085808aca368808d92872395ac1d989) |
| [C] | Separated cached and legacy material pose costs. | [7c216531](https://github.com/aphelion105/northlight/commit/7c21653119eeb0f7c6660e576d4ac29622cacc01) |
| [C] | Reused legacy skin bounds for normal range culling. | [d3b9c7ec](https://github.com/aphelion105/northlight/commit/d3b9c7ecd0d3ab2a854c57bd2fcb2ce0961617ee) |
| [C] | Backed off repeated failed native normal MRT audits. | [c79df59c](https://github.com/aphelion105/northlight/commit/c79df59c1f53b946d26400f82b5810d46e707581) |
| [C] | Inlined ordinary skin-bound outward rounding. | [6b87cafa](https://github.com/aphelion105/northlight/commit/6b87cafa88991d65ccf9c95a6f68f0a248295e03) |
| [A] | Added aurora lighting in Northrend and stronger adjustable indirect lighting. | [54baeabf](https://github.com/aphelion105/northlight/commit/54baeabf5d01eb75ff5433da7af1cd5571baed6f) |
| [C] | Culled hidden normal replay using resolved scene depth. | [98c872da](https://github.com/aphelion105/northlight/commit/98c872dadb417d05d48d80e7b7276ce500102f97) |

### 2026-11-11

15 commits, including 2 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Batched read-only EQUAL material captures on verified DXVK. | [3fc6b718](https://github.com/aphelion105/northlight/commit/3fc6b718cf22faaf98bab9d3d209dc7f3582b14e) |
| [C] | Centralized native draw capture and submission. | [d9b39749](https://github.com/aphelion105/northlight/commit/d9b397493239ee8af998165d2f43cc3f7230143b) |
| [C] | Avoided duplicate allocations in material texture batches. | [22462684](https://github.com/aphelion105/northlight/commit/22462684affd198342ce02855116d74e7a4f6a94) |
| [C] | Reused gated constant clocks for model normal captures. | [b2385af0](https://github.com/aphelion105/northlight/commit/b2385af049d0b9612c400e3ed52401dee3f455b7) |
| [C] | Simplified current-pose range rejection. | [339cb9d3](https://github.com/aphelion105/northlight/commit/339cb9d3a808a90cd06ba8a006a5ab770ba46350) |
| [C] | Avoided repeated normal source budget charges. | [258470c3](https://github.com/aphelion105/northlight/commit/258470c304103ab89976200d986a03d1ea179d56) |
| [F] | Preserved GI and deferred pressure cache destruction. | [9202b077](https://github.com/aphelion105/northlight/commit/9202b0778986d525ffbe011e6bbe3307f7d0fdc9) |
| [C] | Indexed original subdivision vertices directly. | [a0437875](https://github.com/aphelion105/northlight/commit/a04378757b0f63bd4c767fb70b8abecbcdb7b17c) |
| [C] | Reused terrain indices across draw-order changes. | [b4a9e5cf](https://github.com/aphelion105/northlight/commit/b4a9e5cf40eca258a143bdf43a6768e5044bd5b8) |
| [C] | Bound aurora emission to native ribbons and preserved complete sky in HDR. | [b02d24fc](https://github.com/aphelion105/northlight/commit/b02d24fcf2e64f122857b7c90c0625366ce5c4be) |
| [C] | Scaled whole native aurora and GI together and exposed controls in Weather. | [f8af2060](https://github.com/aphelion105/northlight/commit/f8af2060b8c8b1080fdc906d984cfff61ca71616) |
| [C] | **Merge** · Merged native aurora HDR and shared GI controls into integration. | [11f21d4c](https://github.com/aphelion105/northlight/commit/11f21d4cb1221707b1d84eed4e3cea7020855dab) |
| [C] | Batched opaque point-shadow poses in bounded palettes. | [f13666c4](https://github.com/aphelion105/northlight/commit/f13666c4c876992d9c15011e6a4d9908bf87f266) |
| [C] | **Merge** · Merged Aurora integration into point-shadow optimization. | [417025dc](https://github.com/aphelion105/northlight/commit/417025dc4d5c90138b72c7f5ae6c6ceb2f31d19e) |
| [F] | Selected one directional shadow provider and restored HDR solar core. | [ccbcb0d0](https://github.com/aphelion105/northlight/commit/ccbcb0d0dfee34d02010f3d744ece39cad9caede) |

### 2026-11-12

11 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Corrected horizontal rain and snow travel. | [01b2d709](https://github.com/aphelion105/northlight/commit/01b2d7096aca3a51edbc86b47bc76baa7ad1bb3f) |
| [A] | Added Forever atmosphere and celestial rendering. | [0634e962](https://github.com/aphelion105/northlight/commit/0634e9623e68b4f4246d85184a0f78885ceb1934) |
| [C] | Reduced M2 material admission overhead. | [be491fae](https://github.com/aphelion105/northlight/commit/be491faeac64c55cea7ea73a950df747bf440a9c) |
| [C] | Reduced fog work and indexed point-light shadow fixtures. | [67d7b88c](https://github.com/aphelion105/northlight/commit/67d7b88c91f50b4158393a59de92dc1b9c0a66ad) |
| [C] | Integrated sky, HDR, lighting and material changes with quality settings and renderer tests. | [44765ea8](https://github.com/aphelion105/northlight/commit/44765ea8f2a44a9a27d03ecf2196a6c63bf69b6e) |
| [C] | Rejected empty imported fog before shadow integration. | [b5c40cb3](https://github.com/aphelion105/northlight/commit/b5c40cb368ccfec4c9e90bed62247f20db684f5b) |
| [C] | Checked distant M2 materials before capture setup. | [fcbedd92](https://github.com/aphelion105/northlight/commit/fcbedd924f9dad5391b7d07b96042b3ef62836d2) |
| [F] | Calculated current FPS over recent frame intervals. | [0a55b805](https://github.com/aphelion105/northlight/commit/0a55b805ea2533d7bc32d99abbe88b6b963e7830) |
| [F] | Stabilized Python compatibility checks across runners. | [24880873](https://github.com/aphelion105/northlight/commit/2488087366b33c5c02d6614f6e01bfe6ad0578b3) |
| [C] | **Merge** · Merged accumulated renderer integration and FPS fixes into main. | [f7f5cf0d](https://github.com/aphelion105/northlight/commit/f7f5cf0d1d5c65d68180c5c9f3ef7e6951510ce4) |
| [F] | Retained solar HDR headroom during daylight adaptation. | [ec8aa59d](https://github.com/aphelion105/northlight/commit/ec8aa59de7b4e0c8897051a8343b79181c3c69e0) |

### 2026-11-13

8 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Updated world lighting, native light compatibility and installer performance. | [f6fcb7f4](https://github.com/aphelion105/northlight/commit/f6fcb7f40c5a8a75faab8858fdfa1321cfc84f6d) |
| [C] | Reduced renderer size and fixed weather, celestial and lamp rendering. | [ffad4335](https://github.com/aphelion105/northlight/commit/ffad4335affd1a95ded7bbf474d703695fc19dd0) |
| [F] | Fixed shadow state leaks and packaged the Forever atmosphere effects. | [d5e3de53](https://github.com/aphelion105/northlight/commit/d5e3de53d0ff916e45e2c580eb6a22ed9d5dde3b) |
| [C] | Refreshed expansion fog caches and documented complete runtime delivery. | [acaa4ccb](https://github.com/aphelion105/northlight/commit/acaa4ccb701312a48ea643220c054851d2055268) |
| [C] | Kept resource generation compatible with Python 3.9. | [bad14b17](https://github.com/aphelion105/northlight/commit/bad14b173b873be0401b39c5b288dcf97aef0df1) |
| [C] | Kept ambient lighting stable during geometry streaming. | [ff2529a7](https://github.com/aphelion105/northlight/commit/ff2529a76985f1c11d55be3678079b69d70dc739) |
| [C] | Kept sky background independent of foreground context order. | [3789664d](https://github.com/aphelion105/northlight/commit/3789664d68656315b33a9ba1a4e7ec726ad9edbb) |
| [F] | Restored sky-only camera coverage in architecture checks. | [e9b7239d](https://github.com/aphelion105/northlight/commit/e9b7239d4b437b87926b7d9d999f9a4c2d89fa10) |

### 2026-11-14

25 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Merged normal captures across unused shader constants. | [06fbc8b3](https://github.com/aphelion105/northlight/commit/06fbc8b31c385c541c737f7030c1b12089d342dc) |
| [C] | Documented native work ownership and pipeline optimization priorities. | [45653b1c](https://github.com/aphelion105/northlight/commit/45653b1c2031a07d9906f233f680d06e0737cc8f) |
| [C] | Recorded MSAA GPU results and preserved rejected prototype separately. | [16d14da3](https://github.com/aphelion105/northlight/commit/16d14da30a278681af59c6fca8fba892766f02b5) |
| [C] | Preserved UTF-8 in the existing pipeline audit. | [f77e3031](https://github.com/aphelion105/northlight/commit/f77e3031c7f6b0f55714935e58e0c843f8693c6d) |
| [C] | Recorded fused MSAA WorldNormals GPU results without enabling regressions. | [c1897dc3](https://github.com/aphelion105/northlight/commit/c1897dc39e21a9849297200a5da08da4ce8fc0a5) |
| [A] | Enabled measured expanded HDR material fusion on verified DXVK 3.1.1. | [341c80b8](https://github.com/aphelion105/northlight/commit/341c80b86a8af08510c92714a8d32abf84db0328) |
| [C] | Reduced CPU cost of exact single-bone pose bounds. | [e20150ee](https://github.com/aphelion105/northlight/commit/e20150eec26477731291d797da9405f210fb4b8c) |
| [F] | Fixed imported volume fog disappearing below city overhangs. | [eefc50d0](https://github.com/aphelion105/northlight/commit/eefc50d02275ec0b7b32bb93e5b33e9d06a84625) |
| [C] | Reused same-draw material admission snapshots. | [54861f8a](https://github.com/aphelion105/northlight/commit/54861f8a49312ef50da99f477a7e1da3c34526f5) |
| [R] | Removed in-game profiling experiments from shadow preparation. | [637e2524](https://github.com/aphelion105/northlight/commit/637e2524c3dde898ea7af5cfcc5ddec1d5b7bcaa) |
| [C] | Updated HDR timing oracle after removing profile alternation. | [9f862edb](https://github.com/aphelion105/northlight/commit/9f862edb40fe8ef318f6a02752781ffcc9c8e913) |
| [C] | Blended probe GI with authored lighting and reused normal capture sources. | [3e2cf81d](https://github.com/aphelion105/northlight/commit/3e2cf81da02cf769d689a507c3e9ee8d346be6bc) |
| [F] | Fixed indoor precipitation with cached world-space roof coverage. | [adaeaa4a](https://github.com/aphelion105/northlight/commit/adaeaa4a9818635c9fbce931c2fbcb296da0192c) |
| [C] | Cached immutable terrain classification for point shadows. | [ed5d1f0d](https://github.com/aphelion105/northlight/commit/ed5d1f0debf4b03dee8d485cfd3e06dab6a16ee4) |
| [F] | Resolved world and actor shadow visibility in one FP16 pass. | [6eae4dad](https://github.com/aphelion105/northlight/commit/6eae4dad6986af7025b9f75b1298027927c8fd1b) |
| [A] | Prototyped a common fine shadow cascade and compared full renderer costs. | [64684a78](https://github.com/aphelion105/northlight/commit/64684a785c6887b642047ac9e77324caa996809a) |
| [C] | Reused unchanged weather shelter rays and retained measured shader experiment. | [1c970860](https://github.com/aphelion105/northlight/commit/1c970860edfb2726efdc20a88a12c8c9ad524eac) |
| [C] | Separated celestial and godray ownership, trimmed AO composition and reused native weather. | [0fd2776e](https://github.com/aphelion105/northlight/commit/0fd2776e5706ea4ba807a3879268e6342ec596bb) |
| [C] | Validated independent sky controls, fog variants and updated pass contracts. | [f3c0bfae](https://github.com/aphelion105/northlight/commit/f3c0bfae7a93d0011f1b3fa4cbedf512aaed92cf) |
| [C] | Skipped empty HDR sky replay and identity foreground mask work. | [af4a7c1c](https://github.com/aphelion105/northlight/commit/af4a7c1cf7b28c8e486affd1e26bdc4244998ebe) |
| [C] | Batched grass material capture and avoided rigid admission snapshots. | [ed4f773f](https://github.com/aphelion105/northlight/commit/ed4f773f95cfb21ca63bf48cf1f46e3b05684747) |
| [C] | Reduced deferred material state comparison overhead. | [6e981fe2](https://github.com/aphelion105/northlight/commit/6e981fe2362a4584a64e93d5b2040e00b6849e24) |
| [C] | Shared composite inputs and fused lighting smoothing with temporal accumulation. | [88cdb5b2](https://github.com/aphelion105/northlight/commit/88cdb5b215316e6bcad2cba8e8091825a27db1f1) |
| [C] | Refreshed unchanged fog and shadow shader dependency provenance. | [c38e923f](https://github.com/aphelion105/northlight/commit/c38e923fd47346f2e6e53c84bfd6f79fef739444) |
| [C] | Followed shared composite body in AO fold contract. | [b725ae54](https://github.com/aphelion105/northlight/commit/b725ae54de12db3254ea1cf0a6f72b17e6de98c6) |

### 2026-11-15

9 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Optimized zero-weight lighting taps on DXVK 3 and profiled HDR stages. | [10353cb1](https://github.com/aphelion105/northlight/commit/10353cb1cff603581b44b6252414c1db7a1c2350) |
| [C] | Checked AO application in both static smoothing variants. | [423f4dad](https://github.com/aphelion105/northlight/commit/423f4dadec4334a6516b51ff08c48a399a45f09b) |
| [C] | Audited shader inventory and skipped zero-weight GI reads. | [43c9f510](https://github.com/aphelion105/northlight/commit/43c9f510d3b46b9cfec3f43f4f86cf3cdde3a144) |
| [C] | Retained sparse buffer ranges to avoid repeated replay synchronization. | [418c3f34](https://github.com/aphelion105/northlight/commit/418c3f34acd6289b9d884e608a48c8f6e9eda897) |
| [C] | Reused material upload staging across map sizes and documented caches. | [fcfe516d](https://github.com/aphelion105/northlight/commit/fcfe516d3096c87f72f7a68142ea319af14fceb2) |
| [F] | Fixed GI continuity, probe coverage and interior shadow lighting. | [12b96df9](https://github.com/aphelion105/northlight/commit/12b96df90a22859e1f4b8bb38023728337b705e0) |
| [C] | Smoothed local shadow texel transitions and contact hardening. | [ad06f6aa](https://github.com/aphelion105/northlight/commit/ad06f6aa556abd9a95e9470b3866127a7289b90c) |
| [C] | Preserved room lighting and shadowed all native WMO layer lamps. | [5d58d89a](https://github.com/aphelion105/northlight/commit/5d58d89a30429ed179d19d67757631c56eef0977) |
| [C] | Recognized M2 room lighting with its reversed ambient bank. | [11a53c09](https://github.com/aphelion105/northlight/commit/11a53c0910fc50b5ba72555443343ca85d548b0a) |

### 2026-11-16

8 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Deduplicated diagnostic captures and shipped lossless archive tools. | [18289c4b](https://github.com/aphelion105/northlight/commit/18289c4bb2006cf4e6dee09cfaee7c91f263a97d) |
| [C] | Preserved layered room lighting and restored character-select effects. | [535193c7](https://github.com/aphelion105/northlight/commit/535193c73336f8702aa50b647e4fa2bba2f01033) |
| [C] | Completed menu rendering and preserved relighting color and edges. | [82feb10e](https://github.com/aphelion105/northlight/commit/82feb10e28f28f3b34eb12b2ee4173a5402d303b) |
| [C] | Verified room light bank stability and documented shadow scheduling options. | [017ac7a7](https://github.com/aphelion105/northlight/commit/017ac7a7281b3b5d219560a89e4b5062811c780e) |
| [F] | Fixed streaming memory, capture recovery and material relief. | [b86cca40](https://github.com/aphelion105/northlight/commit/b86cca40c2cc0c09b566e6cccbc506732387235f) |
| [C] | Avoided resident scans when native geometry cache reaches its entry limit. | [3d78748f](https://github.com/aphelion105/northlight/commit/3d78748f27ee2cd39a6ea3d36904023d4f104503) |
| [C] | Reused geometry captures across disjoint buffer writes. | [38c664ee](https://github.com/aphelion105/northlight/commit/38c664eecc8ef859d289eec79e0defe239f8894d) |
| [C] | Reused verified geometry aliases and current pose bounds. | [8db308a6](https://github.com/aphelion105/northlight/commit/8db308a60cf226e3c313cf990d03cc6348fcf4f0) |

### 2026-11-17

13 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Kept displacement height fields in GPU-owned resources. | [d66c6dc3](https://github.com/aphelion105/northlight/commit/d66c6dc39c68f7ad3283a754129598fe5067d1e5) |
| [C] | Avoided redundant snapshot writes and declaration eviction scans. | [70ca97a2](https://github.com/aphelion105/northlight/commit/70ca97a2da8e76b886fe1381b058765e739f72ca) |
| [C] | Preserved all material refusal keys within the frame budget. | [1940aa3f](https://github.com/aphelion105/northlight/commit/1940aa3f089591f156e766fc31fe1bcc4d1aeb85) |
| [F] | Fixed foreground fog history leaking into sky around trees. | [03346cec](https://github.com/aphelion105/northlight/commit/03346cec297fb9c9dcabd0a03eaf1cf0ed6dc884) |
| [C] | Prepared 0.3.218.11 capture and fog release. | [cd777565](https://github.com/aphelion105/northlight/commit/cd7775650ec775091b1596d363c8c95e45562195) |
| [A] | Prototyped hardware GPU BVH builders and GI probe transport. | [5a7daa33](https://github.com/aphelion105/northlight/commit/5a7daa33b788589fa023df1be7ef9c3b374ad5e2) |
| [C] | Skipped redundant local-light shadow preparation. | [e2bd3760](https://github.com/aphelion105/northlight/commit/e2bd3760f5cd565d24abe562442d76ba3417bb8d) |
| [C] | Accelerated geometry capture reuse. | [fa6977e0](https://github.com/aphelion105/northlight/commit/fa6977e0f618fe91a30efb54f6e51288975a1fba) |
| [C] | Avoided indirect transport for rejected CPU GI probes. | [fe00d60a](https://github.com/aphelion105/northlight/commit/fe00d60a6c2dcb3cd3edddc54b468112d4e3cb4c) |
| [C] | Accelerated fog pressure path, local shadows and geometry capture. | [52982ed5](https://github.com/aphelion105/northlight/commit/52982ed59ea031c4f2620db9a3cd3eb69c083c9d) |
| [C] | Reduced terrain, shadow replay and capture work for large scenes. | [aba04b2c](https://github.com/aphelion105/northlight/commit/aba04b2c818d8606fa227142e9b8ca6944f045ea) |
| [C] | Documented Wintergarde player shadow capture results. | [14a2b38d](https://github.com/aphelion105/northlight/commit/14a2b38da04e7c764118c7171274a657b0c7fbec) |
| [C] | Applied indoor probe occlusion to posed room-lit models. | [39102969](https://github.com/aphelion105/northlight/commit/3910296939babfb18e20a07e238a7d91d204e40c) |

### 2026-11-18

25 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Batched point-shadow alpha draws and reused captured material constants. | [1443105b](https://github.com/aphelion105/northlight/commit/1443105b77e9e79216b00d4adc0d7f08a823d0e8) |
| [C] | Reused verified actor texel keys and point shadow palette spans. | [89c2101a](https://github.com/aphelion105/northlight/commit/89c2101ad735e7724a7893e92f58557b63a54dcf) |
| [C] | Promoted fog coefficient history and addressed prefix slices directly. | [4e73bf1b](https://github.com/aphelion105/northlight/commit/4e73bf1ba8c21211a818d6d3ea55b36cfbe56204) |
| [C] | Shared model-normal pose storage and batched point casters by bound geometry. | [3baaa913](https://github.com/aphelion105/northlight/commit/3baaa9132deab571c4a99689bbab411ab3eadf31) |
| [F] | Fixed grazing material relief, GI shadow composition and Dalaran sconce lighting. | [c1aef329](https://github.com/aphelion105/northlight/commit/c1aef329a1dd04520b6496435fb94f4062ca17f9) |
| [C] | Recorded matched Northrend gameplay and caster replay costs. | [eeb18262](https://github.com/aphelion105/northlight/commit/eeb1826289b9bf214fa630551ad8ca57103af1a7) |
| [C] | Culled distant M2 sections before geometry and receiver capture. | [a0ad9cd7](https://github.com/aphelion105/northlight/commit/a0ad9cd73cbf7150a5d688c3e79e56377c2e1523) |
| [C] | Traced native M2 section and pose ownership against Northrend capture costs. | [7b6ed467](https://github.com/aphelion105/northlight/commit/7b6ed467500d543ea6af3fa30df32fb665fbe02b) |
| [C] | Carried verified native M2 sections with indexed draws. | [5cea3980](https://github.com/aphelion105/northlight/commit/5cea398052186a04a3c4b3241d755a033b2ac479) |
| [C] | Exercised native M2 handoff in draw routing fixtures. | [33b78082](https://github.com/aphelion105/northlight/commit/33b78082a36608cfad0cd68290589bf398b77395) |
| [C] | Kept release targets alive across queued proxy destruction. | [4db52e20](https://github.com/aphelion105/northlight/commit/4db52e2035c813c6fb1d456c310627a812f20b4c) |
| [C] | Published GI during static mesh staging and skipped redundant capture and stream work. | [94fedcf3](https://github.com/aphelion105/northlight/commit/94fedcf3edf11a58a46a8eda4ecf5cf0f3ae8a40) |
| [C] | Retained the local GI region across shadow allocation retries. | [2860cbb1](https://github.com/aphelion105/northlight/commit/2860cbb1699c6371ec1c256a0230ccc2b98889e9) |
| [C] | Validated the ambient share in the GI composition oracle. | [e2042438](https://github.com/aphelion105/northlight/commit/e20424385be99360b5f5fb71a52a32dcdb35bf98) |
| [C] | Shared alpha coverage calculations across world shadow casters. | [4fe367d5](https://github.com/aphelion105/northlight/commit/4fe367d5656d7feeb6014d1a783a0203a094fc77) |
| [C] | Verified exact triangles across point-shadow cell ordering. | [d64e56fb](https://github.com/aphelion105/northlight/commit/d64e56fba84cfbe6e9484d77c3be8d4c520bf952) |
| [C] | Reused certified material bounds for point shadows and compacted normal capture. | [213e464d](https://github.com/aphelion105/northlight/commit/213e464db327110dd4143abbfde8255b69a13b77) |
| [C] | Leased resident geometry before normal readback and split normal programs. | [994ab782](https://github.com/aphelion105/northlight/commit/994ab7829616d3d294c066cf7315723b036055bf) |
| [C] | Reused verified D3D9 draw state during normal capture. | [098b5f64](https://github.com/aphelion105/northlight/commit/098b5f64f3bf2ad13f1906e04017faa62e7d63be) |
| [C] | Verified sampled draw routing and reentrant mirror reads. | [97a27c5b](https://github.com/aphelion105/northlight/commit/97a27c5b70155f1c9768fb6d0f6d9296f612e735) |
| [C] | Reused exact section poses across material draws. | [aa7bba10](https://github.com/aphelion105/northlight/commit/aa7bba10fe2bd153a04666bdfc25e1f15952ba02) |
| [C] | Shared shadow refresh time across the screen and batched directional casters. | [46854827](https://github.com/aphelion105/northlight/commit/46854827b561819f018f70e243e58ada3e978dcb) |
| [C] | Validated live shadow budgeting and current actor visibility ownership. | [3abf62d6](https://github.com/aphelion105/northlight/commit/3abf62d6b26d98203bfd6af564e899e8657c4c44) |
| [C] | Folded repeated dynamic point casters and specialized sparse cube clipping. | [a39e76a7](https://github.com/aphelion105/northlight/commit/a39e76a7c7235453b6c0eda6ec8c6f1b78681da0) |
| [C] | Shared static caster transform spans across directional shadow sections. | [75742188](https://github.com/aphelion105/northlight/commit/75742188328a558c06f575485ba2a6ca2cb0e148) |

### 2026-11-19

11 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Restored indoor lamp shadows and seeded rebuilt cube faces in one pass. | [f4652519](https://github.com/aphelion105/northlight/commit/f4652519d5f2d80606b5fb1a6c7f67f4ed14c2fa) |
| [C] | Kept reviewed lamp anchors optional in older cache catalogs. | [f420cbb8](https://github.com/aphelion105/northlight/commit/f420cbb841c907777c64c99579eae833d3f14a11) |
| [C] | Reused immutable AutoBump meshes and deferred optional pose reads. | [a3380635](https://github.com/aphelion105/northlight/commit/a3380635b7092a58c60a0e93dc7c98e50e8878e0) |
| [C] | Used matching displacement geometry for the grass GPU reference. | [f826ea22](https://github.com/aphelion105/northlight/commit/f826ea22da45814b765b27320692c541d5de534e) |
| [C] | Reused point-light broad-phase results for static casters. | [4e3fb01a](https://github.com/aphelion105/northlight/commit/4e3fb01acfc39e212a8455d911492926f4d3c4e4) |
| [C] | Indexed static shadow casters at mesh publication. | [f70bbd04](https://github.com/aphelion105/northlight/commit/f70bbd04530fc5ee173285c5d01ca0a9e8191b06) |
| [F] | Resolved AutoBump section bounds on demand and skipped exhausted pose requests. | [afa84414](https://github.com/aphelion105/northlight/commit/afa84414c4dd27f68cea5d8e1addeff208c3a39c) |
| [C] | Tied water mask capture and target residency to frame demand. | [c6579ee9](https://github.com/aphelion105/northlight/commit/c6579ee903f9915fb200c9408197e2ff9e7a348d) |
| [C] | Checked water mask demand against composed HDR and SDR pixels. | [eac6323a](https://github.com/aphelion105/northlight/commit/eac6323a7faf50985ef6d68bcf63e28e5c5f8d40) |
| [C] | Stored water distance in R32F across DXVK sample counts. | [7e5c7af6](https://github.com/aphelion105/northlight/commit/7e5c7af677ec4a191f1130d3940f9ee9cd0c6a06) |
| [C] | Limited DXVK water resolves to trusted game draw bounds. | [8027e5fd](https://github.com/aphelion105/northlight/commit/8027e5fde7a3758dccb9adc1530efc07e6c3c4da) |

### 2026-11-20

2 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Optimized D3D9 rendering for crowded scenes. | [f7abae06](https://github.com/aphelion105/northlight/commit/f7abae06e7ec9f1d68756a396196c8a5ef34c712) |
| [C] | Batched mirrored raster state for material admission. | [867127f7](https://github.com/aphelion105/northlight/commit/867127f775606d6d7b2683ac22622e684e3fd4ac) |

### 2026-11-21

1 commit · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Rendered filtered moonlit sand ripples in Tanaris. | [3ae7c1f1](https://github.com/aphelion105/northlight/commit/3ae7c1f1653da80861b2eb27cdb1c46c227be21a) |

### 2026-11-23

1 commit · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Integrated renderer refactor and Northrend validation tooling. | [e10e8f63](https://github.com/aphelion105/northlight/commit/e10e8f634295e58fde05a57210fddfa71e345cd7) |

### 2026-11-24

32 commits, including 7 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Optimized material capture and crowded-scene lighting. | [c9b62fff](https://github.com/aphelion105/northlight/commit/c9b62ffffb27a5940d67d64e554cdab0061358dd) |
| [A] | Integrated Tideglass 0.1.0 into the refactored renderer. | [3de42e09](https://github.com/aphelion105/northlight/commit/3de42e09b506aa34fe42b6a4f4b93b436000f3f5) |
| [C] | Checked sky ordering through the liquid submission wrapper. | [6d09c644](https://github.com/aphelion105/northlight/commit/6d09c644b9eaa6b163bf23bd8f62c85d38a8f36d) |
| [A] | Added Tideglass support for HDR, multisampling and precipitation. | [e26ce74d](https://github.com/aphelion105/northlight/commit/e26ce74d415bd514e3c6aa7e9a3cbdef1e7f48e9) |
| [F] | Fixed garbled title on the "rebuild required" dialog. | [97edda93](https://github.com/aphelion105/northlight/commit/97edda93504e7e49cc19e3d1e43b078b32a45301) |
| [C] | Skipped the macOS ps probe test on Windows. | [9a6b2dea](https://github.com/aphelion105/northlight/commit/9a6b2deab64795d54eb4e6d812bb4fa6be528ed8) |
| [F] | Restored double-encoded punctuation in docs. | [435c471d](https://github.com/aphelion105/northlight/commit/435c471d0a36b8f066d2ecb89f7106795b3c37f3) |
| [C] | Joined started GI helpers when a later one fails to start. | [00d4bb01](https://github.com/aphelion105/northlight/commit/00d4bb0159134ba580efd54e9ebe733172863f52) |
| [C] | Split relative Zig cache inputs in the renderer relink. | [5c31ad24](https://github.com/aphelion105/northlight/commit/5c31ad24a13f8858a1e75f0db243a7c1378dd319) |
| [C] | Completed refactoring, runtime optimizations, and review fixes. | [88610030](https://github.com/aphelion105/northlight/commit/88610030dadd19057cbdc92daca048c092d2aa8f) |
| [C] | **Merge** · Merged main and preserved the refactored build and MPQ dialog. | [42315d1c](https://github.com/aphelion105/northlight/commit/42315d1c1db4790d6d2a277a76032602cd230f5c) |
| [C] | Kept the Northrend benchmark compatible with Python 3.9. | [f1c6316d](https://github.com/aphelion105/northlight/commit/f1c6316d06ed5f807d70e2cfd799ed6ba5dd901c) |
| [C] | **Merge** · Merged the November Northlight refactor. | [ac5548c0](https://github.com/aphelion105/northlight/commit/ac5548c03fcb44954dd9ac63215411a2162032ed) |
| [C] | Preserved world light catalog work in progress. | [37b99d87](https://github.com/aphelion105/northlight/commit/37b99d87d38c3e46e98358d5fada58d6db4874db) |
| [C] | Shaped red crystal lighting in The Eye. | [238de1c1](https://github.com/aphelion105/northlight/commit/238de1c13d0f59be5691265f3c8e69067911ccc8) |
| [A] | Added independent normals and SSAO debug views. | [7ea71779](https://github.com/aphelion105/northlight/commit/7ea717792f9430827e53383742ee0bf2bb46a081) |
| [C] | Lit the Serpentshrine distiller and cooking pot. | [ac5f5618](https://github.com/aphelion105/northlight/commit/ac5f56185ce281e81d11ca87e0ad54b33db1ad5f) |
| [C] | **Merge** · Recorded the original Tanaris moon-ripple commit. | [cba3e0db](https://github.com/aphelion105/northlight/commit/cba3e0db3195577a7ca7a509e205c9641d8ea011) |
| [C] | **Merge** · PR #27 to preserve the original Tanaris moon-ripple commit. | [e647a275](https://github.com/aphelion105/northlight/commit/e647a275b363eabb5976fc1c7cda089baac39f98) |
| [F] | Restored offline GI transport comparisons. | [ce1bc59a](https://github.com/aphelion105/northlight/commit/ce1bc59aa0e82a4cd442890fe5b81ddf43890e03) |
| [C] | **Merge** · PR #28 to restore offline GI transport comparisons. | [0e9dc652](https://github.com/aphelion105/northlight/commit/0e9dc6529e685c1fa4db121853f6a1bf0167e96f) |
| [F] | Corrected the baked tint of an overexposed Botanica flower. | [74f1eb06](https://github.com/aphelion105/northlight/commit/74f1eb06d4d1836708aaf91c1321bb64e2655276) |
| [F] | Corrected overexposed green rugs in Sethekk Halls. | [b54e8762](https://github.com/aphelion105/northlight/commit/b54e87622c319e876fa98653f4ab924f2fee212d) |
| [C] | Integrated authored material light responses. | [4d790aa9](https://github.com/aphelion105/northlight/commit/4d790aa91987ec2da1b106ad3368a108c049486b) |
| [C] | **Merge** · PR #29 to integrate authored material light responses. | [a481ba3a](https://github.com/aphelion105/northlight/commit/a481ba3aa0eb66f7229149c00cb7390e9c5e1f21) |
| [C] | Tuned the blue gas torch in Shattered Halls. | [0caecac1](https://github.com/aphelion105/northlight/commit/0caecac1b4fc69302fd77e4910594b54e6986467) |
| [C] | Lit native tree canopies with sun and moon. | [7ffa79cf](https://github.com/aphelion105/northlight/commit/7ffa79cf9a2f45e623e5b679d80150a92e661a63) |
| [C] | **Merge** · PR #30 to light native tree canopies with sun and moon. | [c09db11e](https://github.com/aphelion105/northlight/commit/c09db11e17cf59eb5a8ec9d59c5252596fe8901e) |
| [C] | Limited violet instance portal light spill. | [a2218d05](https://github.com/aphelion105/northlight/commit/a2218d05c1cf3934bf969ef6f93bd7c2a2d91071) |
| [C] | Preserved stone detail around Nexus energy wells. | [3149cb59](https://github.com/aphelion105/northlight/commit/3149cb590efb9d4b85e6a2a1e906dd7dea7f7473) |
| [F] | Restored light reception on Nexus white bushes. | [5babf64d](https://github.com/aphelion105/northlight/commit/5babf64dca0b275672cc33196313f419f8547d4b) |
| [C] | Moved Iron Dwarf lamp light out of its housing. | [0a1a3ec1](https://github.com/aphelion105/northlight/commit/0a1a3ec11693938e7b442244481560b5d21b0c1b) |

### 2026-11-25

59 commits, including 3 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Moved Northrend torch light above its opaque head. | [6a7d6a5f](https://github.com/aphelion105/northlight/commit/6a7d6a5f65bd48f51f5c3c6ad314d2f7f866ba38) |
| [C] | Moved ancient orc lamp lights toward their openings. | [065ecc19](https://github.com/aphelion105/northlight/commit/065ecc19442bdba121e48dba2c13d70ec3144be6) |
| [C] | Kept native shadow lighting until a directional source is ready. | [30c549a5](https://github.com/aphelion105/northlight/commit/30c549a57c9830146334619012f9281c067ebb51) |
| [C] | Kept covered scenes on their existing shadow path. | [9cf74b82](https://github.com/aphelion105/northlight/commit/9cf74b82e061be68d5f83afd15a5e408cb4df7fa) |
| [C] | Raised the Scarlet brazier light past its logs. | [96b2fa01](https://github.com/aphelion105/northlight/commit/96b2fa01e40e5d65f40056122ba2531af61ed3ab) |
| [C] | Checked fixture merges against the independent references. | [be39ab8c](https://github.com/aphelion105/northlight/commit/be39ab8c3667361ee5678843696e0c5731d5c7ef) |
| [C] | Raised Mauradon brazier lights above their bowls. | [b2505fd9](https://github.com/aphelion105/northlight/commit/b2505fd9ef5e2a753e9c82670b242de2464867c6) |
| [C] | Kept live candle records valid in world light caches. | [98810c33](https://github.com/aphelion105/northlight/commit/98810c33cb3ce8fda6402ff15cd7f14e60b52836) |
| [A] | Added bounded cyan spill to saronite deposits. | [c0cfa204](https://github.com/aphelion105/northlight/commit/c0cfa204c2f361a9fcb1313128fc3081d4541383) |
| [C] | Allowed GI to finish between animated aurora updates. | [1a7d478a](https://github.com/aphelion105/northlight/commit/1a7d478a7a468a8194aa5aa6c5ae9a5781f1fc77) |
| [C] | Reduced baked tint on two Utgarde Pinnacle rugs. | [21f6d689](https://github.com/aphelion105/northlight/commit/21f6d6893a9ec091a23dee31669463d33c5ac082) |
| [C] | Raised Shadowmoon brazier light into its flame. | [4f3bfd42](https://github.com/aphelion105/northlight/commit/4f3bfd420944a9bc1bd3793e20bd5a051ffa9ee9) |
| [C] | Pinned the stock Blackrock stove firebox light. | [6706e92f](https://github.com/aphelion105/northlight/commit/6706e92f918c80e9074ec60cb2e471266c776076) |
| [C] | Kept the iron dwarf lantern panel lights separate. | [d22146ad](https://github.com/aphelion105/northlight/commit/d22146ad9471057c1502daac7c0bfd726ac4817c) |
| [C] | Preserved prelit model highlights in SDR. | [783ac1ca](https://github.com/aphelion105/northlight/commit/783ac1caa83737514bc3bd3ef4f321a3df2cf88f) |
| [A] | Added a shadowed green light to the chemistry flask. | [af5762c8](https://github.com/aphelion105/northlight/commit/af5762c8989776b4f8cdc82768864d82822c792f) |
| [C] | Tuned the Grizzly Hills trapper lantern light. | [bcdd76f9](https://github.com/aphelion105/northlight/commit/bcdd76f9d14e7021e18f9f302f97584b80cab485) |
| [C] | Limited candle spill in the Booty Bay gunshop. | [1f6933db](https://github.com/aphelion105/northlight/commit/1f6933dbc2e0c52490892eefc7c37c4a4c2f28a2) |
| [A] | Added independent live tree lighting controls. | [79bee966](https://github.com/aphelion105/northlight/commit/79bee966a979fb998db8b984da1d95cc03580ee7) |
| [C] | Raised the Anvilmar lamppost light above the stone cup. | [e0561a85](https://github.com/aphelion105/northlight/commit/e0561a857f6412a2eeb4f409fa09deb23588bcfc) |
| [C] | Raised the large fire pit light above its bowl. | [62b3856c](https://github.com/aphelion105/northlight/commit/62b3856c82678d2c6bebc1392f73ea8f469916ab) |
| [C] | Kept shadow alpha targets during memory trims. | [1d3b262f](https://github.com/aphelion105/northlight/commit/1d3b262fa161f7fbc546a3d460f193430bb1e1b9) |
| [C] | Limited candle spill around the Snobold cave meal. | [f9e6cf03](https://github.com/aphelion105/northlight/commit/f9e6cf03a8ce2b38a3947c73f57855685f37ca36) |
| [C] | Composited SDR surface lighting in linear RGB. | [2b0d4bb6](https://github.com/aphelion105/northlight/commit/2b0d4bb616555c296ebf70aaf559d825e4449d5b) |
| [C] | Raised the Borean blue bonfire light above its bowl. | [06e04ca9](https://github.com/aphelion105/northlight/commit/06e04ca9fa70a756dab1905e58bec7e8b00b152e) |
| [C] | Kept the original catalog guard around the Borean offset. | [94670300](https://github.com/aphelion105/northlight/commit/94670300c3d2f2d439753826acc4beafdc62c2c7) |
| [C] | Uploaded shadowed images without a fallback allocation. | [758557b8](https://github.com/aphelion105/northlight/commit/758557b8cb4ef9e210a4af97e1ba720f3cab6385) |
| [C] | Kept green spill outside the Plaguelands lamp holder. | [8fd61848](https://github.com/aphelion105/northlight/commit/8fd618483751695cb39396452208421fa83d0987) |
| [C] | Handled Aurora worker startup failure. | [77d9b2da](https://github.com/aphelion105/northlight/commit/77d9b2da35e77bdfb06b1d7516e3523c7a2ead3f) |
| [C] | Invalidated the rigid audit when registering a shader. | [e70d3228](https://github.com/aphelion105/northlight/commit/e70d3228ed17d765b445d53273f02cfc3b843591) |
| [C] | Lifted the green orc brazier light above the bowl. | [9a7edd23](https://github.com/aphelion105/northlight/commit/9a7edd2381f56a0015c4a0297cc227d79c417664) |
| [C] | Moved the wolvar cookpot light toward the ember bed. | [87dc3e8d](https://github.com/aphelion105/northlight/commit/87dc3e8d55a0dc7468089e8fb5c8ad1c7e2094bd) |
| [F] | Corrected device state tracking, buffer locks and queued commands and extended validation. | [0ad5a811](https://github.com/aphelion105/northlight/commit/0ad5a811816b3d394e2b01db42c0d132a4359a60) |
| [C] | Lit the stones around Wailing Caverns braziers. | [02310446](https://github.com/aphelion105/northlight/commit/02310446164b3d53628945b12b737e66af843ac2) |
| [C] | Lit the Oracle lampposts in Sholazar Basin. | [47973cab](https://github.com/aphelion105/northlight/commit/47973cabbaa48251c9a1e40cce20abd8a17bea7c) |
| [C] | Lit the Oracle wall lanterns in Sholazar Basin. | [003537ae](https://github.com/aphelion105/northlight/commit/003537ae6e3edb51b8a3db16bb77507096301feb) |
| [F] | Prevented animated torch lighting from being applied twice. | [a5bfef2b](https://github.com/aphelion105/northlight/commit/a5bfef2b8e36704ffc2a51b5dfd9cd783c114d93) |
| [C] | Lit the snowy signpost fixtures in Utgarde Pinnacle. | [0e86321d](https://github.com/aphelion105/northlight/commit/0e86321d8ff8657f2e080d53a312afaa3c919e6d) |
| [C] | Kept Dalaran portal light close to the sill. | [21aa1f4e](https://github.com/aphelion105/northlight/commit/21aa1f4efee9870b47129cf668f9bc53085efe2f) |
| [C] | Pinned offline shader compiler to Windows 11 SDK. | [ccfb55ee](https://github.com/aphelion105/northlight/commit/ccfb55ee8f7f4eaad82bca9ae70e4e7ed94b6b9a) |
| [C] | Contained Dalaran fountain light with the stone basin. | [c64e2e90](https://github.com/aphelion105/northlight/commit/c64e2e901960f46101c5e819e27001e00c654adb) |
| [C] | Applied probe occlusion to rigid room-lit models. | [082874b9](https://github.com/aphelion105/northlight/commit/082874b9beb22e51e2582d752067a437960964df) |
| [C] | Lit the burning ship without leaking through its rails. | [87d06660](https://github.com/aphelion105/northlight/commit/87d06660a47c4bb74379a58a4c6997648e5356e8) |
| [C] | Limited the Halls of Stone machine light to nearby geometry. | [0e7fdcce](https://github.com/aphelion105/northlight/commit/0e7fdcce834f012980767c67d7ce981957b36b70) |
| [C] | Lit the Grizzly Hills signpost from its lantern opening. | [d1a00895](https://github.com/aphelion105/northlight/commit/d1a0089566f3ef35f28e1c5648d247d3f76c09ad) |
| [C] | Lit the phoenix quill from its visible flame. | [bc69f8be](https://github.com/aphelion105/northlight/commit/bc69f8be4a16879e112e4530e4882995ca73cd97) |
| [C] | Lit both sides of the Forsaken signpost lantern. | [80ba7f50](https://github.com/aphelion105/northlight/commit/80ba7f505c4158a5783817a9d1a88162616e3c41) |
| [C] | Kept scattered slot rewrites in the buffer range shadow. | [ea9eb2f6](https://github.com/aphelion105/northlight/commit/ea9eb2f687ac7c8f929a0c7e81a55f1417ec340b) |
| [F] | Repaired the sparse buffer ranges test. | [e786f0ad](https://github.com/aphelion105/northlight/commit/e786f0adcef3be245b69345ee308eb90efd09439) |
| [C] | Reduced red spill from the orange draenei rays. | [ec931519](https://github.com/aphelion105/northlight/commit/ec9315198ec239947ea3a7e6c07e3cd0ae3a661d) |
| [C] | Used cool spill for the blue draenei rays. | [cc381bd1](https://github.com/aphelion105/northlight/commit/cc381bd18cff3ea2e6ffed10f0f0ee13edeeced8) |
| [C] | Staged never-written ranges of oversized buffers instead of syncing. | [51783c8c](https://github.com/aphelion105/northlight/commit/51783c8caf6f4d6950adde4a78f34495a0c64bfd) |
| [C] | Lit the Doomguard hologram pedestal. | [e297c75f](https://github.com/aphelion105/northlight/commit/e297c75f70badcc53317d149d3dad87cfa9ca015) |
| [C] | Kept scaled outdoor M2 lighting in the GI pass. | [7d616673](https://github.com/aphelion105/northlight/commit/7d616673bb37758e1ef6f52e228ef434ec1d66ba) |
| [C] | **Merge** · PR #32 to repair the sparse buffer ranges test. | [eccf65d5](https://github.com/aphelion105/northlight/commit/eccf65d53eb587d09631a76c43cd1cd0555ee649) |
| [C] | **Merge** · PR #31 to keep scattered slot rewrites in the buffer range shadow. | [9acb4333](https://github.com/aphelion105/northlight/commit/9acb4333ebcb81df972249a8e3a2e300466f2c56) |
| [C] | **Merge** · PR #33 to stage never-written ranges of oversized buffers instead of syncing. | [74da9c6f](https://github.com/aphelion105/northlight/commit/74da9c6ff4537c23bf77ad063e1da64682bd2f97) |
| [A] | Ported Northlight and Tideglass to 64-bit clients and reduced capture work. | [cf09809c](https://github.com/aphelion105/northlight/commit/cf09809ca80768b615efb4d7d0943b95f8cb194b) |
| [C] | Packaged the AMD64 combo as a portable Windows release. | [af5c8ff9](https://github.com/aphelion105/northlight/commit/af5c8ff96ae91fc801f598bc86738e6a7f09d8ee) |

### 2026-11-26

30 commits, including 3 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [R] | Removed detached Dun Morogh cave lights. | [d531d07a](https://github.com/aphelion105/northlight/commit/d531d07a8121d05de444d221a685b564b9ea3e18) |
| [A] | Enabled Tideglass liquids and wakes on AMD64 and added an installer. | [b0845f3f](https://github.com/aphelion105/northlight/commit/b0845f3f4206388267046d496824116e378eda88) |
| [C] | Tuned Scholomance fixture spill and candle colors. | [064062c1](https://github.com/aphelion105/northlight/commit/064062c127221b8e8edeab2062b2f2302ab44950) |
| [C] | Respected explicit WMO point shadow flags. | [70913fb5](https://github.com/aphelion105/northlight/commit/70913fb5cd51f52c6d4f30ed6a6c8d79be69c918) |
| [C] | Opened the Iron Dwarf wall lamp light aperture. | [f0e34bc5](https://github.com/aphelion105/northlight/commit/f0e34bc537075346175ab4b394e2b33330023ed0) |
| [C] | Opened the ancient draenei lamp light aperture. | [eccbc6ee](https://github.com/aphelion105/northlight/commit/eccbc6ee29121d3c8a3a046e95f4b19fd248e153) |
| [C] | Omitted detached MOLT lights from the Hyjal ruin. | [8a6c7465](https://github.com/aphelion105/northlight/commit/8a6c74650ff36b13e4e832ccf440249c190dd723) |
| [C] | **Merge** · Integrated main and published provisional world light decisions. | [b2477191](https://github.com/aphelion105/northlight/commit/b2477191abcf046cc9f2cdc92eac8b31e12f03a4) |
| [C] | Verified merged catalogue offsets and linear SDR response. | [d3c3cd5f](https://github.com/aphelion105/northlight/commit/d3c3cd5f5d2a8722eb6d6475ee0cbec224320837) |
| [C] | Translated world lighting catalog and testing guide to English. | [79a4a85a](https://github.com/aphelion105/northlight/commit/79a4a85a598b429ef8108c04b01bc4d5551097a4) |
| [A] | Added live gameplay performance benchmarks. | [010f76f0](https://github.com/aphelion105/northlight/commit/010f76f08acdee396f82ec25d36922abb1dec542) |
| [C] | Qualified foreground gameplay benchmark runs. | [b1b3fb9c](https://github.com/aphelion105/northlight/commit/b1b3fb9c75a5952d8306e06c45d462ae00c3d8f5) |
| [C] | Logged observed gameplay client and renderer settings. | [a3d61396](https://github.com/aphelion105/northlight/commit/a3d6139665829a7510c4eb42a6068cdd1e3364f2) |
| [C] | Revised outdoor emitter profiles, world light catalogue generation and composite shaders. | [c6597f73](https://github.com/aphelion105/northlight/commit/c6597f73b7649011f2675c1545a9b81f19f30500) |
| [C] | **Merge** · Merged world lighting catalog and renderer fixes. | [dde717d8](https://github.com/aphelion105/northlight/commit/dde717d82b7bfc8fd42482c9e172b8cde97bb3b7) |
| [C] | Rejected single-level snow texture lookalikes. | [e801eb98](https://github.com/aphelion105/northlight/commit/e801eb980dfb730264f0aa877366a74d975c74b8) |
| [C] | Rejected single-level snow texture lookalikes. Same lines changed as in `e801eb98`. | [8239cc5e](https://github.com/aphelion105/northlight/commit/8239cc5ef5fb1c5b5ebb8fc926f923aa9c82e4e5) |
| [A] | Added QA scene capture and Ctrl+Alt+F12 shortcut. | [cf6961bb](https://github.com/aphelion105/northlight/commit/cf6961bb693c0f31b08aa0ad894d8e343e1cfcdf) |
| [C] | Optimized model normal MRT and x64 replay batching. | [da8ec338](https://github.com/aphelion105/northlight/commit/da8ec3388ceb2fc51c1c3ae48a3b95d18e1b093d) |
| [C] | Raised x64 CommandStream large-buffer shadow limits. | [b2fb791d](https://github.com/aphelion105/northlight/commit/b2fb791de0f01d50fcc748c2f97782331bf48d5a) |
| [C] | Bounded world capture and avoided zeroing replay buffer copies. | [f84f10a5](https://github.com/aphelion105/northlight/commit/f84f10a51fbe37440533df3b9be4b9250a5072b2) |
| [C] | Diagnosed gameplay benchmark focus failures. | [a3ee523b](https://github.com/aphelion105/northlight/commit/a3ee523b5b921618b5735d5660176375b2de7e49) |
| [C] | Supported additional benchmark locales, clarified resolutions and handled output on a separate drive. | [15d8d10b](https://github.com/aphelion105/northlight/commit/15d8d10b22f1317c1f338fbd44b1a248b13f559c) |
| [C] | Kept large replay copies warm and limited refill bursts. | [6f1aee2e](https://github.com/aphelion105/northlight/commit/6f1aee2ee442b0ca8bf62222e17749a857039238) |
| [C] | **Merge** · PR #37 to use physical display pixels for the benchmark resolution preflight. | [70da40dc](https://github.com/aphelion105/northlight/commit/70da40dc10889021bc5a2fb76bc56f9f4a6f9267) |
| [C] | Reported DXVK command and GPU progress for slow EVENT waits. | [56cd1342](https://github.com/aphelion105/northlight/commit/56cd13429fb9985ddf4f4002e665e427d0cada04) |
| [A] | Added opt-in RenderProfile to gameplay benchmarks. | [08ac9a12](https://github.com/aphelion105/northlight/commit/08ac9a12026fd04e1d335e66cf73b6318f0bc8ff) |
| [A] | Added ability to disable all Northlight effects for a benchmark. | [2198d80f](https://github.com/aphelion105/northlight/commit/2198d80f65d5f44db1858fb102ca80b41eb80ecb) |
| [F] | Fixed failing test on 64 bit linux. | [abdd5e93](https://github.com/aphelion105/northlight/commit/abdd5e931be0cc1c13d2ba87053adcf99c8fcb14) |
| [C] | Reduced DXVK EVENT stalls on x86 camera turns. | [19d76e14](https://github.com/aphelion105/northlight/commit/19d76e14d9a959a1d8adc82920c6e6529d53b481) |

### 2026-11-27

45 commits, including 11 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reduced Ratchet replay and capture costs. | [cfe0fddb](https://github.com/aphelion105/northlight/commit/cfe0fddb4f8781599ada70748770c0538693c406) |
| [C] | Anchored Present timing and streamlined palette root capture. | [0dcdf5ac](https://github.com/aphelion105/northlight/commit/0dcdf5ac4312fd408bb0385186e02cc024b9a34a) |
| [C] | Kept large replay copies warm and limited refill bursts. Same lines changed as in `6f1aee2e`. | [afc2f360](https://github.com/aphelion105/northlight/commit/afc2f3602aba504a7c60484b664e91393abbe90e) |
| [C] | Reported DXVK command and GPU progress for slow EVENT waits. Same lines changed as in `56cd1342`. | [9f6356e7](https://github.com/aphelion105/northlight/commit/9f6356e7a877c8645270680e98ac6b3bb8e23fa4) |
| [C] | Reduced DXVK EVENT stalls on x86 camera turns. Same lines changed as in `19d76e14`. | [70aae4c2](https://github.com/aphelion105/northlight/commit/70aae4c2adf5c2597d00d49b87c1630bfdbe4db0) |
| [C] | Reduced Ratchet replay and capture costs. Same lines changed as in `cfe0fddb`. | [21c5297b](https://github.com/aphelion105/northlight/commit/21c5297bf93f204d157050daa149fea6226736c5) |
| [C] | Anchored Present timing and streamlined palette root capture. Same lines changed as in `0dcdf5ac`. | [935215b3](https://github.com/aphelion105/northlight/commit/935215b36359d95917398715eef724e052208109) |
| [C] | Reused mirrored attachments for hybrid model normals. | [fddebe4e](https://github.com/aphelion105/northlight/commit/fddebe4e16dab2ca4c54bddf1f1336e6309d4629) |
| [C] | Reused scene depth scratch for material capture. | [9212fa5b](https://github.com/aphelion105/northlight/commit/9212fa5b738db319afd635c6ddb7b8a19055f672) |
| [C] | Accelerated Windows material cache hashing. | [d11b6a5f](https://github.com/aphelion105/northlight/commit/d11b6a5f31109270271e46d74f2d6225dff52ea3) |
| [C] | Reduced position and terrain bounds work. | [c1e905ba](https://github.com/aphelion105/northlight/commit/c1e905ba732270841e1969bb4f75490a1cc4d754) |
| [C] | Avoided repeated shadow attachment grid calculations. | [39b2054a](https://github.com/aphelion105/northlight/commit/39b2054a8ec03a7b80f22f1a5df393b741f4b160) |
| [C] | Integrated Tideglass 0.2.0 with the Windows proxies. | [89b2ba24](https://github.com/aphelion105/northlight/commit/89b2ba24537b2422ffda9343106064287e5bb8ce) |
| [C] | **Merge** · Merged Tideglass 0.2.0 Windows proxies. | [3e7b0d09](https://github.com/aphelion105/northlight/commit/3e7b0d0948889cdb80836c9b1432d960c184be2d) |
| [C] | Updated the Direct3D replay tools, benchmark guide and Northrend QA baseline. | [59220675](https://github.com/aphelion105/northlight/commit/59220675d67eba4d2d8488fd40242cde17c21aae) |
| [A] | Ported regional appearance editing and installer review. | [8e443e0e](https://github.com/aphelion105/northlight/commit/8e443e0e374867ed4b1f16c8a036109d7c5a2ff0) |
| [C] | Kept authored room fill on rigid M2 doodads. | [a78db929](https://github.com/aphelion105/northlight/commit/a78db929e9cb4f4faef270eccf38c4526c74da1b) |
| [C] | Applied the reviewed lantern flame to its installed model variant. | [f5ce3463](https://github.com/aphelion105/northlight/commit/f5ce3463b5409cd557fdd6057e80861b12d8fa2e) |
| [C] | **Merge** · Merged 0dcdf5ac into main (anchor Present timing and streamline palette root capture). | [32bc0105](https://github.com/aphelion105/northlight/commit/32bc0105f8ad79b5b6ac71be76e9a44762cc2c76) |
| [C] | **Merge** · Merged cf6961bb into main (add QA scene capture and Ctrl+Alt+F12 shortcut). | [be24ba73](https://github.com/aphelion105/northlight/commit/be24ba7350bda0399b11a530da171b060f5cd00a) |
| [C] | Verified benchmark effect overrides against D3D9 logs. | [6aaffbe3](https://github.com/aphelion105/northlight/commit/6aaffbe3d917ec0f574e5d9f3cba5893bff1b054) |
| [C] | **Merge** · PR #38 to add ability to disable all Northlight effects for a benchmark. | [a21c2358](https://github.com/aphelion105/northlight/commit/a21c2358c9f52e5b646ef8d3b2b97e7ff6c0c068) |
| [C] | Kept merged rigid props out of the actor shadow radius. | [c4a919a5](https://github.com/aphelion105/northlight/commit/c4a919a588fe9985bf6790ba932fa610bf1e3736) |
| [A] | Ported grouped settings menu to the D3D9 overlay. | [1e944399](https://github.com/aphelion105/northlight/commit/1e94439996ddfce25a243fd47f3dbbe1590d3576) |
| [C] | **Merge** · Merged aphelion105 main with proxy and settings updates. | [02c9c3f3](https://github.com/aphelion105/northlight/commit/02c9c3f31e76e3da8ad8fa7dff6e634b6bc0c9e6) |
| [C] | **Merge** · Merged rigid lamp shadow fix into main. | [539547e9](https://github.com/aphelion105/northlight/commit/539547e9b2adc173a4c960355c775430f6795451) |
| [F] | Restored source-owned lamp shadow exclusions. | [db0d81fd](https://github.com/aphelion105/northlight/commit/db0d81fdd080d83ad650205294697fb0dd53ae69) |
| [C] | Built the world cache in parallel map parts. | [c1d2af78](https://github.com/aphelion105/northlight/commit/c1d2af7836d498f664739c0fb4372c28ce56ed9a) |
| [C] | Built the instance maps from one shared queue, reusing continent models. | [679c9bba](https://github.com/aphelion105/northlight/commit/679c9bba7b83ba687cf274cfa66289d284fe23a5) |
| [C] | Documented the world cache build speed work. | [4f873446](https://github.com/aphelion105/northlight/commit/4f873446c70085a0f49a776927337e0656f3ea6c) |
| [A] | Added indoor probe lighting for the Northlight 0.4.1 release. | [5d5e078c](https://github.com/aphelion105/northlight/commit/5d5e078c8a9bf32d23624ba484e025339fee7a22) |
| [C] | **Merge** · PR #39 to keep FGS2 v3 room diffuse metadata in the bulk writer and check it against the per-vertex layout. | [43c8c5c8](https://github.com/aphelion105/northlight/commit/43c8c5c8e81ceb44c12107b9bfe5419fe76e3e17) |
| [C] | Rebuilt scene caches for indoor probe lighting. | [d1f0a801](https://github.com/aphelion105/northlight/commit/d1f0a80178ed7454587182dfe06cf007f454dcf2) |
| [C] | Applied the reviewed lantern flame to its installed model variant. | [9b920c15](https://github.com/aphelion105/northlight/commit/9b920c157e8248b96f21fa8ac5795738b347e027) |
| [C] | **Merge** · Merged Chomp room-lit M2 and hanging lantern fixes. | [1b6ec681](https://github.com/aphelion105/northlight/commit/1b6ec6819d0f88ed5c7819290c21712801fc6f52) |
| [C] | **Merge** · Merged upstream main into fix/lantern-anchor-variant. | [d8074590](https://github.com/aphelion105/northlight/commit/d8074590b202bc8cc92c815ee73d881d65ee5681) |
| [C] | Made rigid M2 baked room lighting configurable. | [55d73c57](https://github.com/aphelion105/northlight/commit/55d73c57a47b7fcfcc5d6c9fc762319fab7e1db3) |
| [C] | **Merge** · Merged upstream main into fix/lantern-anchor-variant. | [55967415](https://github.com/aphelion105/northlight/commit/559674155322abbbccf25586911f46a13a538f70) |
| [C] | **Merge** · PR #40 to fix broken inn lantern data and allow for variants of emitters. | [5b62b2f4](https://github.com/aphelion105/northlight/commit/5b62b2f461d336bd729d59b048dc025b8ed43df6) |
| [C] | Kept the Northlight settings interface in English. | [373c50aa](https://github.com/aphelion105/northlight/commit/373c50aa347077581c1b721ee69a8ade7f2fef11) |
| [A] | Added live world draw distance control. | [a94460e2](https://github.com/aphelion105/northlight/commit/a94460e248c0fce586a934d4c5bdc59716f90573) |
| [A] | Added the rotating Valgarde benchmark and reduced renderer replay work. | [128a698c](https://github.com/aphelion105/northlight/commit/128a698c3a98eaba1facc4adfe98ff95cb5e0790) |
| [F] | Restored indoor GI and AO across x64 client updates. | [762c467e](https://github.com/aphelion105/northlight/commit/762c467e7c970b6399bc39b9d4b7d5629aa0c0df) |
| [C] | Aligned gameplay benchmark markers with renderer QPC. | [882ead97](https://github.com/aphelion105/northlight/commit/882ead97dbeaf6fe9e0a038e9d4679edfdc34a8a) |
| [C] | Applied sheltered probe bounce to baked room surfaces. | [b8337027](https://github.com/aphelion105/northlight/commit/b83370274c40faa5a6393c9628166c2f38449b62) |

### 2026-11-28

56 commits, including 10 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reused unmark stencil state across compatible DXVK draws. | [1f08b862](https://github.com/aphelion105/northlight/commit/1f08b862a5a3a2bae0e16625e10bf19221eacb74) |
| [C] | Kept benchmark staging usable at the NTFS link limit. | [e77b8bb9](https://github.com/aphelion105/northlight/commit/e77b8bb95e92f90bbd5d99f354ab8b1949054a43) |
| [C] | Reduced normal map cache churn on x64. | [2a3d1669](https://github.com/aphelion105/northlight/commit/2a3d16690ac55aacad401a5bb6f3597849df6744) |
| [C] | Reused model-normal replay bindings on x64 DXVK. | [ab6f945c](https://github.com/aphelion105/northlight/commit/ab6f945cd9a828103ceeb7e6e425749d3d425ea9) |
| [C] | Rejected unknown build_renderer.py arguments. | [989d447e](https://github.com/aphelion105/northlight/commit/989d447ecd5b4f65b8ea29e92ec6d411a610bf6b) |
| [C] | Read build manifests as UTF-8. | [8ebca3bc](https://github.com/aphelion105/northlight/commit/8ebca3bc43571fd6a763ca74883b5f48ec888962) |
| [C] | Checked every effects shader entry against effects.hlsl. | [73e91486](https://github.com/aphelion105/northlight/commit/73e9148682fd1d2a01724c2ba45c943996b8cfd2) |
| [C] | Kept the default Zig local cache in the repository. | [b31d117e](https://github.com/aphelion105/northlight/commit/b31d117ecb8511f2f188e24bdfb88986fbac52f8) |
| [C] | Replaced the renderer DLL only after both links succeed. | [f58e9ac3](https://github.com/aphelion105/northlight/commit/f58e9ac3676b596e9dd3a49c8339674dd4031756) |
| [C] | Kept the per-build identity out of the shared compile flags. | [eae2d9d4](https://github.com/aphelion105/northlight/commit/eae2d9d43c298365a7570d109bf8e85760f41c1b) |
| [F] | Ensured the renderer relinks even when the build identity stays the same. | [1bb279ac](https://github.com/aphelion105/northlight/commit/1bb279ac6d6fe4bfaa33b5bf0d4fe08705b96f1a) |
| [C] | Ran independent build generators concurrently. | [e0fac10b](https://github.com/aphelion105/northlight/commit/e0fac10b56a9c552ed8e02aaddcfdd9fedd15276) |
| [C] | Reused point-shadow bounds and render target state. | [914fe53e](https://github.com/aphelion105/northlight/commit/914fe53e0b981f90ea417a2d0b1388b41f561945) |
| [C] | **Merge** · PR #41 to fix renderer DLL builds and reduce compilation time. | [72d76728](https://github.com/aphelion105/northlight/commit/72d7672864665c8ec1e5a5e7607cb99e3ca45f4a) |
| [C] | Profiled D3D9 mirror resets and pose certificate misses. | [58780ea2](https://github.com/aphelion105/northlight/commit/58780ea2f6557d05f1fd942351543bc05f45777c) |
| [A] | Added an opt-in model-normal sample grid for x64 DXVK. | [fb2ffb13](https://github.com/aphelion105/northlight/commit/fb2ffb139a5cf3cc48d013defbc27c13a4c67e18) |
| [C] | Unbound the rain mask before the game changes its targets. | [56ab837a](https://github.com/aphelion105/northlight/commit/56ab837a5c2665d1a6f2d15b05177d30a39b541a) |
| [C] | Tested that Reset releases the frame's world depth and target. | [1ce7d6c9](https://github.com/aphelion105/northlight/commit/1ce7d6c9680213ea6bbe034036a8aa5904041d90) |
| [C] | Kept the llvm-mingw tool names in the combo configure. | [925c8fb5](https://github.com/aphelion105/northlight/commit/925c8fb5bf1b614d8369ee2bbd36815c81d349d3) |
| [C] | Configured the combo core from an empty CMake cache. | [d16d9b36](https://github.com/aphelion105/northlight/commit/d16d9b367895d4d22554ed3d355b94cbf548fca5) |
| [C] | Listed the x86 asset bundle among the combo products. | [ea76c8c8](https://github.com/aphelion105/northlight/commit/ea76c8c8eebd25e16171fa8891b3e7d774e0a34c) |
| [C] | Reported missing build tools and an unreviewed export clearly. | [1881280f](https://github.com/aphelion105/northlight/commit/1881280f89ce22fc84ca054798bedd3401800610) |
| [C] | Documented what --jobs controls in the combo build. | [6782d8e1](https://github.com/aphelion105/northlight/commit/6782d8e1faaf2a5d9ce578970a33b1feb4e6c6e8) |
| [C] | Tested the combo build's configure and product wiring. | [ea823f73](https://github.com/aphelion105/northlight/commit/ea823f73dc4bafb4b7f7837e07df735ebcddff7f) |
| [C] | Left IDE folders out of the renderer source identity. | [feb140ec](https://github.com/aphelion105/northlight/commit/feb140ecd0ba8d5c9043a57a34a085dd74ae097a) |
| [C] | Stopped polling non-event queries after their GetData fails. | [73941965](https://github.com/aphelion105/northlight/commit/73941965b5d08a8adf6e2e242a08499089816a2b) |
| [C] | Said which thread createNow runs on. | [5c70ac4a](https://github.com/aphelion105/northlight/commit/5c70ac4af01bf6e611e7e36b75b3401ece12fe0c) |
| [C] | Tracked pending queries with a flag instead of searching. | [42ec8c50](https://github.com/aphelion105/northlight/commit/42ec8c5010120f401a60b79931ad286d1a6ce2e5) |
| [C] | Audited only Sets that reached the device. | [256af5c2](https://github.com/aphelion105/northlight/commit/256af5c2c9a9b4146b30ca61a3ee91971c64c893) |
| [F] | Prevented query results larger than the polling buffer from being read. | [b5c9867c](https://github.com/aphelion105/northlight/commit/b5c9867c4f5682b9030287e2eb23ac8240abb0df) |
| [C] | Described the Reset fixture precisely. | [4b0c376e](https://github.com/aphelion105/northlight/commit/4b0c376e4f3ba4b22ac6be5dbba68f148a59e0ad) |
| [C] | Covered full oversized query results through StreamDevice. | [c232c586](https://github.com/aphelion105/northlight/commit/c232c586f8d5d6a3255a1affca5e5e4e7d551fd3) |
| [C] | Required an executed rain MRT check to pass. | [6dc097ce](https://github.com/aphelion105/northlight/commit/6dc097cefb16474392e3e37ad58cc1cf7ddb18f1) |
| [C] | Preserved renderer inputs and reported missing Tideglass sources. | [8832d84a](https://github.com/aphelion105/northlight/commit/8832d84a474ae0f2c16cc30f647e049a99b023f3) |
| [C] | Audited only successful changes to live D3D9 state. | [3c8e0dde](https://github.com/aphelion105/northlight/commit/3c8e0ddefaad0e732c57a22f8d8c0fefd126cc27) |
| [C] | **Merge** · PR #45 to stop polling non-event queries after their `GetData` fails. | [05525ace](https://github.com/aphelion105/northlight/commit/05525acebb889581824e2da20b021b9e3e44baaf) |
| [C] | **Merge** · PR #46 to never poll a query result larger than the poll buffer. | [f83ea40c](https://github.com/aphelion105/northlight/commit/f83ea40cc625a16034a0baee9b9be0281aabb29c) |
| [C] | **Merge** · PR #47 to document which thread calls createNow. | [c8955900](https://github.com/aphelion105/northlight/commit/c89559000ba10cb9e6bc276be1c88226a3606787) |
| [C] | **Merge** · PR #48 to track pending queries with a flag instead of searching. | [8d1f2189](https://github.com/aphelion105/northlight/commit/8d1f21897644b569c0d38ee5db6fd0ae90260d1e) |
| [C] | **Merge** · Merged main into the state-audit fix. | [ba26d8b3](https://github.com/aphelion105/northlight/commit/ba26d8b388e91d769fc53721f50c3ff3a9e3ce7a) |
| [C] | Documented the pinned StormLib CMake requirement. | [a69a6177](https://github.com/aphelion105/northlight/commit/a69a617716f655ba34dece33e15bbe093118a6ec) |
| [C] | **Merge** · PR #42 to add a GPU regression test for Reset releasing the frame's world references. | [6ccc7fa5](https://github.com/aphelion105/northlight/commit/6ccc7fa522bb504e6e1d391130f06f7ebb7e853b) |
| [C] | **Merge** · PR #43 to unbind the rain mask before the game changes its render targets. | [f200b3e1](https://github.com/aphelion105/northlight/commit/f200b3e1b5e446474f9ebda0fc81acc4b8fb33fd) |
| [C] | Read the fake-device trace after replay drains. | [39bac5dd](https://github.com/aphelion105/northlight/commit/39bac5dd9d9ae4cb721f0d2fc524d51f406dc905) |
| [C] | **Merge** · PR #44 to correct the Tideglass combo build and expand its tests. | [4c57bf9d](https://github.com/aphelion105/northlight/commit/4c57bf9dd5e97e294879beedd9ba6cdb94997da9) |
| [C] | **Merge** · PR #49 to audit only Sets that reached the device. | [23c9cf0c](https://github.com/aphelion105/northlight/commit/23c9cf0cc0005e361db71a73c2848d1ce958f6ec) |
| [C] | Checked current rain mask and command stream contracts. | [54e266d6](https://github.com/aphelion105/northlight/commit/54e266d68daaaca25d43a35d4babe631416b777f) |
| [C] | Kept wide-open WMO interiors in distant Tideglass reflections. | [f2bc2688](https://github.com/aphelion105/northlight/commit/f2bc2688e14e68f56afa06a57013269185b2820e) |
| [C] | Listed the WMO openings test in the test inventory. | [0306f06c](https://github.com/aphelion105/northlight/commit/0306f06ca1ffd492972e2c8aa6660e00b6a15971) |
| [C] | Kept half-lit outdoor players out of the interior composite. | [414ffcec](https://github.com/aphelion105/northlight/commit/414ffcec9c50d3624a8f954f2c050ba153a702b8) |
| [C] | Kept baked indoor lighting consistent across WMO layers. | [75373843](https://github.com/aphelion105/northlight/commit/753738436eeacbef752be571888987b9082e067d) |
| [C] | Preserved native room lighting on posed M2 receivers. | [540bd6e1](https://github.com/aphelion105/northlight/commit/540bd6e1225c36b10be7b2594cea7ddb5f0d75d7) |
| [C] | Fused DXVK M2 material capture in SDR and HDR on x86 and x64. | [009def44](https://github.com/aphelion105/northlight/commit/009def443529bc16f2f9a195c0fed57d22cb0738) |
| [C] | Attenuated moonlight through procedural and native clouds. | [9751fcc6](https://github.com/aphelion105/northlight/commit/9751fcc6431cfb84f64e3c68980cdca5b48294be) |
| [C] | Kept moving outdoor actors out of the room lighting pass. | [2e492dac](https://github.com/aphelion105/northlight/commit/2e492dac9a3df7a766b3b17716c36add738a8a1e) |
| [C] | Verified the lunar actor visibility shader route. | [41db446f](https://github.com/aphelion105/northlight/commit/41db446f4c9e6697e3b0c738c0bcafd9ebd98fd9) |

### 2026-11-29

37 commits, including 6 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Retained distant terrain in directional shadow cascades. | [ee4601a0](https://github.com/aphelion105/northlight/commit/ee4601a044d7a6298a7f978563086bc4f7d57b9e) |
| [C] | Shared cloud shadow data with sunlight and lit native sky flashes. | [cb720ae1](https://github.com/aphelion105/northlight/commit/cb720ae1092676a927931546b0ae5b6442d50249) |
| [A] | Integrated the source-linked x64 Vulkan client and corrected Tideglass rendering. | [399cdf47](https://github.com/aphelion105/northlight/commit/399cdf47631794a8ba02f4d9ff1a20e9b79ea020) |
| [F] | Restored grass lighting over authored M2 surfaces. | [16e207f3](https://github.com/aphelion105/northlight/commit/16e207f3256ce52a2995cac6828da1e6657eae25) |
| [C] | **Merge** · PR #50 to keep WMO interiors with large openings in distant Tideglass reflections. | [5eb1922c](https://github.com/aphelion105/northlight/commit/5eb1922c2e3fe1734c41d7ad6a56b5dc090245aa) |
| [C] | Selected the current WorldRenderer API in screen-effects includers. | [5bdb7b97](https://github.com/aphelion105/northlight/commit/5bdb7b970c4c44177a3f8ed84c50397f02808bf4) |
| [C] | Modeled the linear SDR composite in the GI fallback oracle. | [73ff0981](https://github.com/aphelion105/northlight/commit/73ff0981776127185409e95976dadee4214f53be) |
| [C] | Ran capture fixtures through a short path alias. | [f6e05a0f](https://github.com/aphelion105/northlight/commit/f6e05a0f46b682e8a963111a9aed74e32ab03ab1) |
| [C] | Named the misfiled d3dcompiler in the pin error. | [e6832513](https://github.com/aphelion105/northlight/commit/e68325132e51ea2bbcccf3349ab3b7320f63d68e) |
| [C] | Gave the lamp variant asset stub an origin(). | [de39f736](https://github.com/aphelion105/northlight/commit/de39f7360f0ba5845852e26ef14bbc6a1267deab) |
| [C] | **Merge** · PR #51 to repair GPU test fixtures, including the lamp variant asset stub. | [55dd93be](https://github.com/aphelion105/northlight/commit/55dd93bed669e45d31f74a3fcc70912058e2cf4f) |
| [A] | Bundled DXVK 3.2 as the default backend. | [34b635d7](https://github.com/aphelion105/northlight/commit/34b635d7db4d5329a61521dca3086b8cae75bfd4) |
| [A] | Enabled DXVK 3.2 for expanded HDR material and temporal zero weight. | [75ed6518](https://github.com/aphelion105/northlight/commit/75ed6518ca148add1c247798e6382fd32bfe942d) |
| [C] | Recorded the post-rebase DXVK 3.2 verification results. | [2492c9f4](https://github.com/aphelion105/northlight/commit/2492c9f47eae85f29356a35845ebada2ed791197) |
| [C] | Recorded the DXVK 3.2 in-game results for the x64 and x86 clients. | [93076eb4](https://github.com/aphelion105/northlight/commit/93076eb4e5fc0bd71a2d363a6375eb81a1dbebe5) |
| [C] | Recorded the DXVK 3.2 covered-window stall check and closed phase 3. | [d785cf8e](https://github.com/aphelion105/northlight/commit/d785cf8e65de018055a8e7b0d8ac2036da9afe3d) |
| [C] | Postponed DXVK 3.1.1 cleanup and removed local files from the plan. | [10ff29f8](https://github.com/aphelion105/northlight/commit/10ff29f8be4e461c6f5f4482a25e274aef4bb0b7) |
| [C] | Read the FGS2 v3 room diffuse block once. | [cd570306](https://github.com/aphelion105/northlight/commit/cd570306875486813baba1e09c4922cb27801eba) |
| [C] | **Merge** · PR #53 to read the FGS2 v3 room diffuse block once. | [527b88fc](https://github.com/aphelion105/northlight/commit/527b88fc5db9693965a93096e7dcda1b8ecd749e) |
| [C] | **Merge** · PR #52 to bundle DXVK 3.2 as the default backend. | [60758a3c](https://github.com/aphelion105/northlight/commit/60758a3c26178084eb90013603d579a27a19373b) |
| [F] | Fixed replay envelope timing, negative-entry and diagnostics issues. | [584b292b](https://github.com/aphelion105/northlight/commit/584b292bee8be44b94e00c8e21c9ad8281d95cc8) |
| [F] | Fixed translucent depth and DXVK regression checks. | [9d490dbd](https://github.com/aphelion105/northlight/commit/9d490dbdb431ec66204e0d5ce9b426d42b61a70a) |
| [C] | **Merge** · PR #54 to fix replay envelope timing, negative-entry and diagnostics issues. | [bd9feb09](https://github.com/aphelion105/northlight/commit/bd9feb095af840c4dc4937aa408de7a1b7997e6f) |
| [A] | Added a live world draw distance slider. | [b2b21c07](https://github.com/aphelion105/northlight/commit/b2b21c07c3df05310a55a1b10dbfd0d256cadc86) |
| [C] | **Merge** · PR #55 to add a live world draw distance slider. | [8623f36e](https://github.com/aphelion105/northlight/commit/8623f36e6bf2e7adeb91313458f21e83ac18884e) |
| [C] | Expanded the changelog with changes since v0.3.218.17 and the Windows 0.4.1 version banner. | [d14f289f](https://github.com/aphelion105/northlight/commit/d14f289f8b7bd02c299fa3f4e2cac450e67329a8) |
| [C] | Added release history covering celestial lighting, clouds and shadows after v0.3.218.17. | [ceb1c8b9](https://github.com/aphelion105/northlight/commit/ceb1c8b9e809f5b5cd78cc098239fc2ae0309b7b) |
| [C] | Located Tideglass x64 inputs from code signatures. | [d5e3d5f6](https://github.com/aphelion105/northlight/commit/d5e3d5f6cd9e889d5f213171311481738dc61552) |
| [C] | Reflected x64 transports in Tideglass owned reflections. | [cfa547a5](https://github.com/aphelion105/northlight/commit/cfa547a596ed2c2cf8b4185d048dac1a40177ca3) |
| [C] | Gave Tideglass live reflection asset slots to the displays nearest the camera. | [e25c5e10](https://github.com/aphelion105/northlight/commit/e25c5e10fa73e8cff59e84f7ae828e24a39848f6) |
| [C] | Documented the x64 transport reflection work. | [142a259e](https://github.com/aphelion105/northlight/commit/142a259e1ee93c6228b413fd97fd81082e9f2919) |
| [C] | Made procedural sky clouds opt-in. | [e0380aff](https://github.com/aphelion105/northlight/commit/e0380aff07d99ba10bb5a36ad5a793bca60c5567) |
| [C] | Scoped installer process checks to the selected WoW folder. | [978d74dd](https://github.com/aphelion105/northlight/commit/978d74ddcccb391e83a71e459dfc21f3fb819de7) |
| [C] | Scoped installer process checks to the selected WoW folder. Same lines changed as in `978d74dd`. | [65140cf5](https://github.com/aphelion105/northlight/commit/65140cf5777ea5a1ab0c018880e4f7b5b3131ff2) |
| [C] | Built the Northlight renderer as C++23. | [6bb6a83b](https://github.com/aphelion105/northlight/commit/6bb6a83bc69c4708514c24ce6d813ca9c9774c6d) |
| [C] | Modernized renderer resource lifetimes and settings modes. | [53c1cca2](https://github.com/aphelion105/northlight/commit/53c1cca27ade4e382d3fc5bd70f12d82bf0a3bbe) |
| [C] | Reused tracked geometry and constants for model normals. | [e2e00d6c](https://github.com/aphelion105/northlight/commit/e2e00d6cc6ad87e23f504430d5f10594a845c3a5) |

### 2026-11-30

50 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | **Merge** · Merged e2e00d6c into pr 56 transports (reuse tracked geometry and constants for model normals). | [510ed838](https://github.com/aphelion105/northlight/commit/510ed838f0e0ee0867e0e62163ab0191b71cccdd) |
| [C] | Reflected Tideglass transports on x86 and native Vulkan. | [d3085b6b](https://github.com/aphelion105/northlight/commit/d3085b6b172b0664a5b66ccd6092020b680c02eb) |
| [F] | Fixed Vulkan scenery build and x64 layout test compilation. | [e01bb6a4](https://github.com/aphelion105/northlight/commit/e01bb6a4aa2e49f11571314533437c97eba0c423) |
| [C] | **Merge** · PR #56 to reflect Northrend transports in Tideglass on x86, x64 and native Vulkan. | [d9b3c386](https://github.com/aphelion105/northlight/commit/d9b3c3867f1f79a333408910de1280b142617217) |
| [C] | Aligned fog depth and celestial lighting and profiled world composition. | [f30ed25f](https://github.com/aphelion105/northlight/commit/f30ed25f1498c7ab93ea6e2db3decab027054369) |
| [C] | Dated the 0.4.1 release and documented the November 30 package refresh. | [68a6006f](https://github.com/aphelion105/northlight/commit/68a6006fb200e0569f1ca05e9502d38a9697dce5) |
| [C] | Kept clock-only celestial lighting on the native orbit. | [c2976325](https://github.com/aphelion105/northlight/commit/c2976325a0b0f9eba1d8472dff372a2c56d73ff5) |
| [C] | Fused M2 material and model normal capture on x86 and x64. | [643a2219](https://github.com/aphelion105/northlight/commit/643a22190d0197a67f6d50783d09e3a0767d626c) |
| [C] | Documented M2 capture and celestial orbit updates. | [d896d74e](https://github.com/aphelion105/northlight/commit/d896d74e27fa5b56c8ad0b2d7469827bb3c228b6) |
| [C] | Documented unreleased celestial and model capture fixes. | [ef093d4a](https://github.com/aphelion105/northlight/commit/ef093d4a4d6c82472ae8655b3ff3983ed577d144) |
| [C] | Folded the unreleased sun, moon and renderer fixes into the 0.4.1 notes. | [485d3a9f](https://github.com/aphelion105/northlight/commit/485d3a9fc9361d6ad9905e899c579b47e865ebe2) |
| [C] | Preserved sky fog and glare around thin silhouettes and sky-only views. | [2c6b41ea](https://github.com/aphelion105/northlight/commit/2c6b41ea167bbf709c65ede0cbfbd1a27959d90f) |
| [F] | Stabilized clock-only solar transmission as the disc enters view. | [7ed70b9a](https://github.com/aphelion105/northlight/commit/7ed70b9a363f48b4f46828a21d4ab24674fd63aa) |
| [C] | Applied regional celestial controls to standalone x64 sky billboards. | [a520a826](https://github.com/aphelion105/northlight/commit/a520a8269c94fb0d8a4e562ae066c95b0404bce7) |
| [C] | Honored Forever orbits and regional solar controls in standalone D3D9. | [f1f97ebd](https://github.com/aphelion105/northlight/commit/f1f97ebd37ba1fa69e93c075095a9c4118fb8eb5) |
| [C] | Preserved fog coverage on thin foliage in HDR. | [5a215112](https://github.com/aphelion105/northlight/commit/5a21511230de0ef480bad775275e7919ad4f11d1) |
| [C] | Applied regional halo tints and reduced fog atlas passes. | [0db47aa2](https://github.com/aphelion105/northlight/commit/0db47aa2b391f22878ac43afe39a918d553b047f) |
| [C] | Replaced Tirisfal skybox solar artwork in clock-only mode. | [85227a09](https://github.com/aphelion105/northlight/commit/85227a095e39c338a1129c56805d4777a3a9436a) |
| [F] | Fixed volumetric shadow sampling and rain composition. | [06118ab7](https://github.com/aphelion105/northlight/commit/06118ab74f359d2047df0cc970de08d68d1d6dad) |
| [C] | Preserved world rain streaks and fixed indoor GI influence. | [2d51aad1](https://github.com/aphelion105/northlight/commit/2d51aad11394af238c57e8153cbebb6deeb9b2c8) |
| [C] | Batched GameScene coverage draws and selected material mode automatically. | [3c48da72](https://github.com/aphelion105/northlight/commit/3c48da72450c55d8891ed4e3be5f03ca1dbda24e) |
| [A] | Added an experimental Vulkan layer for the stock x64 client. | [ec843c8e](https://github.com/aphelion105/northlight/commit/ec843c8e8a95a02732f102c952766e27a8ca7ece) |
| [A] | Ported contact AO into the Vulkan layer and documented it for handoff. | [64fded36](https://github.com/aphelion105/northlight/commit/64fded36e567c7e2f4e6c758b5dbf4f59f0c822c) |
| [C] | Read the camera projection live in the Vulkan layer. | [59f77201](https://github.com/aphelion105/northlight/commit/59f77201591aaf35156f4be3a6dfc10e67a4a339) |
| [A] | Added tests for the Vulkan layer. | [6ef7cc77](https://github.com/aphelion105/northlight/commit/6ef7cc773cd5d04784d0d6803e79b2afea9b4a44) |
| [C] | Classified draws in the Vulkan layer. | [677a6d01](https://github.com/aphelion105/northlight/commit/677a6d01592859a33b6c1b43ea701ee599baba0b) |
| [A] | Added masks, fog preservation and resource freeing to contact AO in the Vulkan layer. | [cbe45ea8](https://github.com/aphelion105/northlight/commit/cbe45ea8803c61fdde96cf9f51b81d4b560b1f48) |
| [C] | Left colour bounce to future GI code in the Vulkan layer guide. | [ce467847](https://github.com/aphelion105/northlight/commit/ce467847830b68a0a0fe18961fca3c8c9cff5f01) |
| [C] | Renamed the prototype Vulkan launcher to launch_vulkan_layer.ps1. | [e7fa9bfb](https://github.com/aphelion105/northlight/commit/e7fa9bfb62311d98a12046a2910d8abedde1b719) |
| [A] | Added the Vulkan loader stub, package builder, AO default, GPU tests and player instructions. | [3194b09a](https://github.com/aphelion105/northlight/commit/3194b09a50484d93642d8581f2e0151fd3181c2b) |
| [C] | Required a named game folder to install the Vulkan layer package. | [77839989](https://github.com/aphelion105/northlight/commit/77839989c79d0f7d5a744bc5eb7fe826553e4009) |
| [C] | Planned the migration of Northlight's features to the Vulkan layer. | [8ef44a82](https://github.com/aphelion105/northlight/commit/8ef44a82c664c6c08a0f2ed34b42cf3fd88e42f6) |
| [C] | Read the camera and world state in the Vulkan layer (groundwork G1). | [739d0f10](https://github.com/aphelion105/northlight/commit/739d0f10e292d418d4fe1638aff32899f08f2ea7) |
| [C] | Ran the Vulkan layer's passes through an effect host (groundwork G2). | [2cad68c9](https://github.com/aphelion105/northlight/commit/2cad68c9c21f195c1ec2eb05b5b2f29173ca745d) |
| [F] | Restored LF line endings changed on this branch. | [5f9f652e](https://github.com/aphelion105/northlight/commit/5f9f652e87db004f2df2c7b997befcb5ac7ee4fb) |
| [C] | Preserved existing files when publishing Vulkan layer packages. | [ab721447](https://github.com/aphelion105/northlight/commit/ab7214473f843833c48cec0953918c36842821ef) |
| [C] | Checked solar volume target sizes through the shared camera registers. | [0f4bda84](https://github.com/aphelion105/northlight/commit/0f4bda84be6fc07d8f93d20ae940118aadd9f8fe) |
| [C] | Owned Vulkan effects per device and kept debug markers out of AO. | [f47694a8](https://github.com/aphelion105/northlight/commit/f47694a8d8c8d4ad56a6a2e835defb435b66e280) |
| [C] | **Merge** · PR #57 for the first Vulkan layer prototype on the stock x64 client. | [57991baf](https://github.com/aphelion105/northlight/commit/57991baf5fb07803f5dd0cebc5af8b7520b42f69) |
| [F] | Repaired celestial regression fixtures against current renderer contracts. | [475c6d80](https://github.com/aphelion105/northlight/commit/475c6d80bd0ee42be7f6bfc328df50f84b5c83f3) |
| [C] | Documented Vulkan lifecycle and celestial validation fixes for 0.4.1. | [7cea5821](https://github.com/aphelion105/northlight/commit/7cea58217cc4ee35dcac99dfc2a3b842a913ffc6) |
| [C] | Preserved local fog, geometry and lighting shader revisions. | [41086058](https://github.com/aphelion105/northlight/commit/41086058e6a7819d259d617ad9ec0522df321948) |
| [C] | Preserved renderer capture, settings and resource lifetime work. | [32aabf8a](https://github.com/aphelion105/northlight/commit/32aabf8a4950fb7921c12af404ab320c04d182fc) |
| [C] | Recorded renderer integration notes and the stock Vulkan port plan. | [ce5b8eae](https://github.com/aphelion105/northlight/commit/ce5b8eaee8d2a6a7b2d2877107204a901fea6a67) |
| [C] | **Merge** · Merged local renderer work with the current 0.4.1 branch. | [c40ae600](https://github.com/aphelion105/northlight/commit/c40ae600c4ff2dec5b7c742de315c9f0ca291997) |
| [C] | Kept palette instance diagnostics in the merged material renderer. | [238b7370](https://github.com/aphelion105/northlight/commit/238b7370aa1341b3f1f8c57632c17909d8ef2e3a) |
| [C] | Discovered x64 camera and view fields from the running client's accessors. | [a85efc8e](https://github.com/aphelion105/northlight/commit/a85efc8e6e9fc64a040c5216b282ebce6e580629) |
| [C] | Documented x64 camera compatibility in 0.4.1. | [f1ade705](https://github.com/aphelion105/northlight/commit/f1ade705e6c70efd98039ba3cdc6517e27919ccd) |
| [F] | Resolved x64 camera accessors by operand flow and the map filename format. | [9a9e171c](https://github.com/aphelion105/northlight/commit/9a9e171c0e41ce238ffb76810b4ce5579dc9783b) |
| [C] | Documented x64 camera signature coverage and in-game validation for 0.4.1. | [4d8d941d](https://github.com/aphelion105/northlight/commit/4d8d941d766181cb88d594e9fabef500a6e701fb) |

## December 2026

### 2026-12-01

13 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Preserved small animated sections in detailed character shadows. | [d21409e5](https://github.com/aphelion105/northlight/commit/d21409e524a75244536c73e63677ab257339984f) |
| [C] | Preserved world annotations and sunlight in rain. | [9d979999](https://github.com/aphelion105/northlight/commit/9d979999acce1349a59aacbf17dd468e5dfa23bc) |
| [C] | Let lights held by characters cast point shadows. | [31dee06f](https://github.com/aphelion105/northlight/commit/31dee06fdd21ff783327473411ec40dd73961124) |
| [C] | Updated local light tests for the refactored shader and source. | [d6fd6bc9](https://github.com/aphelion105/northlight/commit/d6fd6bc9dfd5570a074617ffd37c9a56fe465b80) |
| [C] | **Merge** · Merged 9d979999 into held light shadows (preserve world annotations and sunlight in rain). | [d5eb8b9c](https://github.com/aphelion105/northlight/commit/d5eb8b9cf57661894c32baf74f007629f817d409) |
| [C] | Profiled scene and EVENT costs and reduced replay capture overhead. | [3cfc2d4e](https://github.com/aphelion105/northlight/commit/3cfc2d4e8abca9b23a278ad2411ac46c7a8b0ad7) |
| [C] | Skipped shadow admission bookkeeping when the distance cut is inactive. | [7689cfdd](https://github.com/aphelion105/northlight/commit/7689cfddd462d08538dbf6920d77a62fec64519b) |
| [C] | Reduced fused GameScene material work and animated model submission costs. | [7e7fa6bb](https://github.com/aphelion105/northlight/commit/7e7fa6bbb42ac28a6b9a5c72c1ceb1ac60e1af8c) |
| [C] | **Merge** · Merged 7689cfdd into held light shadows (skip shadow admission bookkeeping when the distance cut is inactive). | [a26d92c6](https://github.com/aphelion105/northlight/commit/a26d92c638e8cdfb2f05b02938e04eecfb0133aa) |
| [C] | **Merge** · Merged 7e7fa6bb into held light shadows (reduce fused GameScene material work and animated model submission costs). | [86d12250](https://github.com/aphelion105/northlight/commit/86d122501a4a67582f40a1ea5cf836f234048bbf) |
| [C] | **Merge** · PR #58 to let lights held by NPCs cast point shadows (default off). | [d0cb33a6](https://github.com/aphelion105/northlight/commit/d0cb33a62a4155860a46ca6ae08e055622bb3bb5) |
| [C] | Organized documentation into topic folders. | [32474310](https://github.com/aphelion105/northlight/commit/324743103cd4e9be948c19f738f29050e024febf) |
| [C] | Revised agent guidance and renderer architecture notes. | [9f0528ea](https://github.com/aphelion105/northlight/commit/9f0528eaf24b42b8a9715cadba623d659b707cad) |

### 2026-12-02

34 commits, including 5 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Fixed half-texel shadow filtering and restored x64 proxy shadows. | [c5743060](https://github.com/aphelion105/northlight/commit/c5743060fc621b1d56c7a7e1705f8b1eca9bd7b7) |
| [C] | Profiled original DX9 shader pairs and world update lifecycles. | [d1da988d](https://github.com/aphelion105/northlight/commit/d1da988dda6339ac2eb98d9df574ca74a484d3cc) |
| [A] | Added the x64 D3D11 renderer and scene refraction through rain across backends. | [16b4dde3](https://github.com/aphelion105/northlight/commit/16b4dde371325de435c390c7b4ddf063377410f1) |
| [C] | Reused resident shadow masks across mesh publications. | [1461ebae](https://github.com/aphelion105/northlight/commit/1461ebaea9c6dfb1e23112a638979216dd12387b) |
| [C] | Reserved GPU timestamp spans for a selected DX9 shader pair. | [8ed6953b](https://github.com/aphelion105/northlight/commit/8ed6953b33d4d1759f515127f324e87f6f4fa876) |
| [C] | Rendered detailed lens snow that melts into refracting rivulets. | [ae53af40](https://github.com/aphelion105/northlight/commit/ae53af4074193a41de8385dc4c5c5a54acec6779) |
| [C] | Transferred water from moving lens drops into their trails. | [bf7f5d2a](https://github.com/aphelion105/northlight/commit/bf7f5d2ac2203de7af3911bd3bf00fd6268529b8) |
| [C] | Let small lens drops run out and leave a drying film. | [93da4795](https://github.com/aphelion105/northlight/commit/93da4795b68c02366dcb9af9bf747ea562da8ea0) |
| [C] | Prioritized reusable DX9 BVH geometry within the material cache budget. | [8a4b11a2](https://github.com/aphelion105/northlight/commit/8a4b11a23b836abde489ccaf9158b41507eb0d14) |
| [C] | Eased exhausted lens drops into a narrowing wet trail. | [fd4e8d6c](https://github.com/aphelion105/northlight/commit/fd4e8d6c9f38c88c7a74dd50b517961e1c0afc8c) |
| [C] | Flattened the refracting head as a lens droplet drains. | [b6a28f72](https://github.com/aphelion105/northlight/commit/b6a28f727a43279242c864c34c2b2ee52bde91d6) |
| [C] | Recorded single-client DX9 BVH route comparisons. | [81fc6d36](https://github.com/aphelion105/northlight/commit/81fc6d36e9caa1120a51540b4ee8aa55e15f03ee) |
| [C] | Kept wet branches and drain incoming heads through lens junctions. | [15530243](https://github.com/aphelion105/northlight/commit/15530243fdb03bc5a8dfe0cfbf7b9bc55faac048) |
| [C] | Continued the wet channel through bead pickups and length limits. | [023b656a](https://github.com/aphelion105/northlight/commit/023b656a3addc3dcbc2ee264f6208a65586d8ad6) |
| [C] | Carried a merging water drop along the heavier bead trajectory. | [8acbe763](https://github.com/aphelion105/northlight/commit/8acbe76320a80b0938b4f32adc185769338c3140) |
| [C] | Measured and reduced DX9 GI atlas writes by channel and cascade. | [2d4c8aa4](https://github.com/aphelion105/northlight/commit/2d4c8aa4eb4a4dd8c385b8607b2723a5e8181e0e) |
| [C] | Matched the wet junction width to the exposed donor film. | [7feb1404](https://github.com/aphelion105/northlight/commit/7feb140415449820db6ee273ff7e50f2fe566cd4) |
| [C] | **Merge** · Merged rain and snow lens simulation into main. | [aef6ae96](https://github.com/aphelion105/northlight/commit/aef6ae967c47b83532fbc33bf450373380c93b3d) |
| [C] | Kept reusable DX9 shadow mesh pieces indexed under cache pressure. | [515d9f0a](https://github.com/aphelion105/northlight/commit/515d9f0a6cec2b7950c0465e9081ff56f098cb00) |
| [A] | Added branching hoarfrost, rime and wind-driven sand on the camera lens. | [ca5d37fd](https://github.com/aphelion105/northlight/commit/ca5d37fd2f500d7549d9ba2cbbad2bfe0312b758) |
| [C] | **Merge** · Merged hoarfrost, rime and sandstorm lens effects into main. | [bd9ff3b8](https://github.com/aphelion105/northlight/commit/bd9ff3b8432543e7a65b2ce6dbf25babf914d07d) |
| [C] | Checkpointed the source-linked Native Vulkan integration. | [9d1a9a9b](https://github.com/aphelion105/northlight/commit/9d1a9a9b10420765835ae653353336239e0d7842) |
| [C] | Checkpointed the stock x64 Vulkan DLL layer. | [bf84c80b](https://github.com/aphelion105/northlight/commit/bf84c80b1f8a77bd4bba7e3f8bd76834752a3f0b) |
| [C] | Kept DX9 material profiling out of the Native Vulkan checkpoint. | [2a745e12](https://github.com/aphelion105/northlight/commit/2a745e12e492379ed352a8c193dd35e917b8f20b) |
| [C] | **Merge** · Kept DX9 profiling out of the Vulkan layer checkpoint. | [80653bea](https://github.com/aphelion105/northlight/commit/80653bea0020799bfc82e4e808f5852301253dd6) |
| [C] | Reused D3D9 viewport and material state and profiled crowd submissions. | [d3564931](https://github.com/aphelion105/northlight/commit/d356493155b4bfedbd9cc135bf1fe86fbd1a7a26) |
| [C] | Recorded D3D9 crowd128 measurements and idle-host checks. | [e89b5997](https://github.com/aphelion105/northlight/commit/e89b59972ab8ef3a2e1e95e0af43df0a1b6fed5c) |
| [C] | Expanded native D3D11 renderer effect parity. | [e1b33f88](https://github.com/aphelion105/northlight/commit/e1b33f8806cee0951e3e477c66252fcc0710defa) |
| [C] | Documented building and running Native Vulkan from main. | [6a9aeee5](https://github.com/aphelion105/northlight/commit/6a9aeee51841a973bf7decaca84f57b189b1a119) |
| [C] | **Merge** · Merged source-linked Native Vulkan while preserving current lens rendering. | [01bf8dab](https://github.com/aphelion105/northlight/commit/01bf8daba5d1fd1f678bfd5e3268680f4d91074a) |
| [C] | **Merge** · Merged the stock Vulkan layer with current weather, D3D11 and benchmark support. | [a1cf3ca9](https://github.com/aphelion105/northlight/commit/a1cf3ca984a21d09950c2b53d7e1e7e71909a60b) |
| [C] | Preserved sand on attachment-only views and pin native build inputs. | [ba1a77b9](https://github.com/aphelion105/northlight/commit/ba1a77b910572e7b2df26447d58b365015f3ca6f) |
| [C] | Documented the original client data required by the default native build. | [060a0ab1](https://github.com/aphelion105/northlight/commit/060a0ab189975f647b4a7e6861a5edd313bcd345) |
| [C] | Refreshed the 0.4.1 release notes for Native Vulkan and the stock layer. | [cfdd6efd](https://github.com/aphelion105/northlight/commit/cfdd6efdc2e147800ebceade9de813255f397b9c) |

### 2026-12-03

4 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Expanded D3D11 build info when installing ReShade. | [4ea73816](https://github.com/aphelion105/northlight/commit/4ea738165f3d3487c39a2d41b0425aaaaf0218cb) |
| [C] | Updated vulkn package script to output zip into same dir as loose files. | [b55e92d6](https://github.com/aphelion105/northlight/commit/b55e92d645baca6e330a79d9b18cbce98e00c208) |
| [C] | Updated Vulkan layer documentation to fix inaccuracies. | [51d6d03a](https://github.com/aphelion105/northlight/commit/51d6d03a7317524a00b2de9798b24e8a38d3717f) |
| [A] | Added opt-in D3D9 sampler deltas and early normal refusal. | [0d2f5f1c](https://github.com/aphelion105/northlight/commit/0d2f5f1c4e848953dcf2276e41984f4ae2638f57) |

### 2026-12-04

18 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Cleaned up the DXVK 3.2 migration plan and related code comments. | [ccff5ea5](https://github.com/aphelion105/northlight/commit/ccff5ea5f3c0725d6b16e5a67787395b19a949d0) |
| [C] | Revised the x64 Vulkan layer guide. | [8876163c](https://github.com/aphelion105/northlight/commit/8876163cabe586fa7786cca5a7f1dcd9817315b4) |
| [A] | Added requirements and an implementation plan for native Vulkan injection. | [8e74e7f2](https://github.com/aphelion105/northlight/commit/8e74e7f24684689f4784f2f9f0508f56feca3d5a) |
| [C] | Connected Vulkan layer features to the shared D3D9 settings. | [1a8f279a](https://github.com/aphelion105/northlight/commit/1a8f279a4ab217b722c447c8d22f6f2e4595f84e) |
| [C] | Moved Vulkan layer tests to shared settings keys. | [92ce5f3c](https://github.com/aphelion105/northlight/commit/92ce5f3c0326361a8864312ed98d3284860d6a89) |
| [C] | Moved Vulkan layer tools to shared settings and evidence switch. | [c3b75502](https://github.com/aphelion105/northlight/commit/c3b75502ebe953d444ba3dc62b1313f5fc6c58af) |
| [A] | Added rule to AGENTS.md about running `--update-discovery` after creating a test. | [7444b088](https://github.com/aphelion105/northlight/commit/7444b088a074375b51aa6d63614f2d736ea22f8c) |
| [R] | Retired Vulkan layer `ao.ini` feature keys and env switches. | [95110a67](https://github.com/aphelion105/northlight/commit/95110a67c5c2a98e66ae4b56ef13f139a7a6ffd0) |
| [C] | Marked acceptance criterion AC-7 complete in the Vulkan parity plan. | [ed4f0e3a](https://github.com/aphelion105/northlight/commit/ed4f0e3a8149448f151c7d3a7c6b78be6f88a972) |
| [C] | Scheduled long tests first using previous run times and scaled workers with CPU count. | [c6885752](https://github.com/aphelion105/northlight/commit/c68857526a01cdb8bdfc0625cf6269e6d53a872c) |
| [F] | Fixed `test_gameplay_benchmark` and `compare_vulkan_haze`  CI failures. | [28e12bba](https://github.com/aphelion105/northlight/commit/28e12bba6e395801350e24e0bc7d054a6e797ce8) |
| [F] | Fixed fragile comparison in `test_project_harness.py`. | [d413c971](https://github.com/aphelion105/northlight/commit/d413c971e0e40ea92b12e34408b0ae71de8ff7cf) |
| [C] | Applied GpuBudgetMs to Vulkan layer passes. | [7ad64741](https://github.com/aphelion105/northlight/commit/7ad64741c1bf64e31c00c6e4f854c912ab16ff15) |
| [A] | Added script to parse `northlight-renderer.log` files. | [1feefd59](https://github.com/aphelion105/northlight/commit/1feefd599a1540b2ebef9855984d311ec8fa1e09) |
| [A] | Added optional layer host hooks to shared settings overlay. | [5590805d](https://github.com/aphelion105/northlight/commit/5590805dcdd9ea74dd4b58203ab400a30fb433be) |
| [F] | Updated stale DXVK 3.1.1 test values and corrected a text encoding error. | [096ed8c8](https://github.com/aphelion105/northlight/commit/096ed8c87cb010cc51cd26840530440098f1554a) |
| [A] | Added present-time settings overlay renderer to Vulkan layer. | [a910dfa3](https://github.com/aphelion105/northlight/commit/a910dfa35a825a68f2424d873e6707d1e584265d) |
| [C] | Hosted the shared settings panel in the Vulkan layer. | [08954994](https://github.com/aphelion105/northlight/commit/08954994f0ad59d9e5e1d0aed8de6f9025ffa212) |

### 2026-12-05

39 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Skipped settled DX9 fog atlas rows on x64. | [55648c7c](https://github.com/aphelion105/northlight/commit/55648c7cd15e6225ee9f2c537d4ab6908c14ce16) |
| [C] | Reused D3D11 composite targets and specialized fog filtering. | [eb6ac5b9](https://github.com/aphelion105/northlight/commit/eb6ac5b9dd5cb6f2181323108e49063a35685055) |
| [C] | Rewrote Vulkan parity tracker against the D3D9 proxy. | [9c4f77bb](https://github.com/aphelion105/northlight/commit/9c4f77bb0c7bdda6d0bc36e07a6e6d5a5ec4d8e8) |
| [C] | Updated the Vulkan architecture guide, parity decisions and migration plan. | [6872d482](https://github.com/aphelion105/northlight/commit/6872d482c4e014f5aee6a905ff985eb0dc91615a) |
| [C] | Profiled DX9 fog atlas stages and updated Northlight 0.4.1 changelog. | [5eb44ebd](https://github.com/aphelion105/northlight/commit/5eb44ebd760e96ad766b4c2871ce500e1769f1a7) |
| [C] | Updated decisions file with test run results. | [6eea744f](https://github.com/aphelion105/northlight/commit/6eea744f6e1d410ab71f711c3c2aca517dd441a7) |
| [C] | Ignored VS 2026 CMAKE files. | [f32d26a1](https://github.com/aphelion105/northlight/commit/f32d26a16e6365e02aa992f6cd606d223fa70e08) |
| [A] | Added ReShade SDK location fallbacks to D3D11 CMake script. | [7dfa677b](https://github.com/aphelion105/northlight/commit/7dfa677b939f30ff784cbbd3475b568bd28fe95a) |
| [A] | Added HDR10 output and stabilized color switching on native D3D9. | [9ce1a702](https://github.com/aphelion105/northlight/commit/9ce1a702efcac82e673160314fac4b98f5d48464) |
| [A] | Added Photo Mode controls to the local game fixture. | [e89af013](https://github.com/aphelion105/northlight/commit/e89af013aa28348848519503c8b66e1b79e8a7ca) |
| [C] | Spread cold local-light shadows across x64 DXVK camera pans. | [a42c9bba](https://github.com/aphelion105/northlight/commit/a42c9bba9a79b49e6499a161739563d21ed08a6d) |
| [C] | Accepted a family list in the Vulkan layer evidence switch. | [3ff97b3a](https://github.com/aphelion105/northlight/commit/3ff97b3a3d379d6289d425f12be73d140db3753b) |
| [C] | Passed an evidence family list from the benchmark and layer launcher. | [f5e6a4e2](https://github.com/aphelion105/northlight/commit/f5e6a4e25d4b59cfe557b62ba6abfad5b22ac6a9) |
| [C] | Improved native D3D9 rendering and aligned x86 and x64 paths. | [2edd5fe2](https://github.com/aphelion105/northlight/commit/2edd5fe2626f3c859d99c36bb9cdad39a43d7809) |
| [C] | Compiled D3D9 AO and bloom entries for the Vulkan layer. | [88b5b807](https://github.com/aphelion105/northlight/commit/88b5b80716315f4562908981f83c162dccf7c354) |
| [C] | Avoided native D3D9 geometry readback stalls and streamlined HDR transfer. | [d136c561](https://github.com/aphelion105/northlight/commit/d136c561cf706ceb76fd2b8cfb197743e9df61f1) |
| [A] | Enabled the verified model normal sample grid on x86 DXVK. | [db28c262](https://github.com/aphelion105/northlight/commit/db28c262eb5d423a8618d2333785c25906fbf532) |
| [C] | Set per-family evidence tokens in the Vulkan layer GPU harness. | [d493cbfd](https://github.com/aphelion105/northlight/commit/d493cbfd12ea74237c4b3243117a04e985761b34) |
| [F] | Corrected Windows timer rounding that slowed test execution. | [022a2bd5](https://github.com/aphelion105/northlight/commit/022a2bd584e1ade9e2424e08e08e331c4ee12229) |
| [C] | Prepared native D3D9 material resources outside scene submission. | [f0e87b57](https://github.com/aphelion105/northlight/commit/f0e87b5741d3ebb2837d5f26bb612cbf6b7a1704) |
| [C] | Kept material cache device oracles in sync with resource preparation. | [8b0cfd94](https://github.com/aphelion105/northlight/commit/8b0cfd94f7e26e3aed7c5e6e43a944c67d839ebf) |
| [C] | Improved test_prepare_worker_windows performance on Windows. | [65d5b671](https://github.com/aphelion105/northlight/commit/65d5b6716dc45f6363ba046e5869f34894eeb58d) |
| [C] | Ran D3D9 contact AO in the Vulkan layer under evidence. | [bd3b8f04](https://github.com/aphelion105/northlight/commit/bd3b8f042ccada4a2e5c53e206117acf07b7b0ac) |
| [C] | Cached managed artwork mip reads across camera frames. | [e320cb2c](https://github.com/aphelion105/northlight/commit/e320cb2cfcf71cd59df1587aa9ae0dcc67d7132f) |
| [C] | Used a native-valid shader for single-pass water capture. | [809d1245](https://github.com/aphelion105/northlight/commit/809d1245b4090241aec663974a0f702076d2054c) |
| [C] | Shared native backend selection with the replay build. | [6e075b9d](https://github.com/aphelion105/northlight/commit/6e075b9d920f44565fe93a14c625d9e89a73893c) |
| [C] | Checked water resolve under the current normals-view gate. | [6d637af2](https://github.com/aphelion105/northlight/commit/6d637af2da148e6654603ba36242425d7a19b351) |
| [C] | Exercised native water fallback in the state equivalence test. | [e6ecf561](https://github.com/aphelion105/northlight/commit/e6ecf5617faac0dab85a553f191227602305ca94) |
| [C] | Sampled D3D9 contact bloom in the Vulkan layer and added NO_BLOOM. | [2b363f32](https://github.com/aphelion105/northlight/commit/2b363f32184df76005d0279fc55815a96bf815e9) |
| [C] | Kept Vulkan layer effects on when the updated client draws the world inline. | [edc9ba9c](https://github.com/aphelion105/northlight/commit/edc9ba9cdfc48b0cc8ce5cbb9116e3e6b9c820d3) |
| [C] | Documented the gxDxgiPresent setting needed to display the F11 menu. | [38628dba](https://github.com/aphelion105/northlight/commit/38628dba35d237a7e0a709e0d7f328a4b63068e3) |
| [F] | Fixed Vulkan layer world-pass detection and inline journaling from review. | [7f82ddba](https://github.com/aphelion105/northlight/commit/7f82ddbae6f2c2ffd5319df491179320e455b7ea) |
| [A] | Added a cache-aware Photo Mode launcher and profiles for crowded scenes. | [326a73ee](https://github.com/aphelion105/northlight/commit/326a73eee3a9207c4f4efe2d910dfb73f709a428) |
| [C] | Measured cold camera motion against equal-time rehearsal. | [3823ca23](https://github.com/aphelion105/northlight/commit/3823ca23b3b6acfc79f6793a973031083f782002) |
| [A] | Added measured Quality environment profile for crowded Photo Mode. | [060dfcdc](https://github.com/aphelion105/northlight/commit/060dfcdc3ece73a4c811073aa97df2317eb96634) |
| [C] | **Merge** · Merged current main with native D3D9 Photo Mode improvements. | [f5de4e5b](https://github.com/aphelion105/northlight/commit/f5de4e5b91d30df2ebaf5e7c1cf7c021c196e899) |
| [C] | Published the x86 and x64 Photo Mode profiles and updated 0.4.1 release notes. | [36f939fd](https://github.com/aphelion105/northlight/commit/36f939fd1ed23a4112a581847c6355a9e4855463) |
| [C] | Kept D3D11 HDR controls aligned with the shared settings contract. | [8c9a6047](https://github.com/aphelion105/northlight/commit/8c9a604712c24704544f1fbc3c88a2288201724d) |
| [C] | Preserved full Quality effects in Ratchet Photo Mode. | [1eff4053](https://github.com/aphelion105/northlight/commit/1eff405367b603b92c113f79d34f6ba5d627d993) |

### 2026-12-06

36 commits, including 2 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Tested the supported automatic wind direction at its documented boundary. | [c84f5415](https://github.com/aphelion105/northlight/commit/c84f54152a8d1046762d76233deb04ab422e6112) |
| [C] | Documented frame scheduling in the historical full Quality measurements. | [c31d13ca](https://github.com/aphelion105/northlight/commit/c31d13ca523726bcd366b065adc48363d2b49b8d) |
| [C] | Verified packaged native D3D9 and DXVK startup on x86 and x64. | [33082d88](https://github.com/aphelion105/northlight/commit/33082d88d88ad3033b779a3662ab2d088323f586) |
| [C] | Exercised current HDR, weather and material capture contracts. | [320c55d4](https://github.com/aphelion105/northlight/commit/320c55d43c686cd230c4410f51a22e29528aef3c) |
| [C] | Shared the world-name blend predicate between D3D9 and the Vulkan layer. | [174594dd](https://github.com/aphelion105/northlight/commit/174594ddac2817f7c1a14a85b64f125e1f8b4a93) |
| [C] | Improved GPU test performance on Windows. | [f7458a53](https://github.com/aphelion105/northlight/commit/f7458a536148ad7e86207796b2c14a680affe0d4) |
| [A] | Enabled the DXVK 3 window colour workaround on fresh installs. | [e10eed4e](https://github.com/aphelion105/northlight/commit/e10eed4eac82766cbbb3b1b3f0f6dc98b4109042) |
| [F] | Repaired GPU fixtures and made four tests independent of the installed client build. | [9ade1d90](https://github.com/aphelion105/northlight/commit/9ade1d9088dc7cdb3f6fda3e8c6cf944745d6027) |
| [F] | Restored masked HDR minimap tiles and verified full-quality Ratchet pans. | [a7a1840a](https://github.com/aphelion105/northlight/commit/a7a1840a750b5bc30d3ae76e3d50d9b4bc42e08b) |
| [C] | Preserved the native HDR minimap marker in a single pass. | [789b7f02](https://github.com/aphelion105/northlight/commit/789b7f0298229cc6ceca951654a924dcdfd0a5d7) |
| [C] | Protected world names from layer AO and bloom with a name mask. | [dcde8ff9](https://github.com/aphelion105/northlight/commit/dcde8ff9c007b3f72af3657290b3fe56928ffb26) |
| [C] | Detected installed D3D9 backends and kept Photo Mode internal. | [80c542cd](https://github.com/aphelion105/northlight/commit/80c542cd112e4800a3888c3314ffd05028a4cc49) |
| [F] | Restored the optional AO GPU comparison on current WorldRenderer. | [437adcd2](https://github.com/aphelion105/northlight/commit/437adcd2273033006aebe7d719f04bc4b612170d) |
| [C] | Kept Windows backend auto-detection expectations platform-specific. | [3caf0a32](https://github.com/aphelion105/northlight/commit/3caf0a326c643f0a3e907306d73344eba86d6daa) |
| [C] | **Merge** · Merged dcde8ff9 into native D3D9 parity (protect world names from layer AO and bloom with a name mask). | [59e91882](https://github.com/aphelion105/northlight/commit/59e918826ec91ca496651537de24e326cb0b6f4d) |
| [C] | Documented the Vulkan layer D3D9 AO and bloom path. | [d0bf7ad5](https://github.com/aphelion105/northlight/commit/d0bf7ad5241e01d3ad865e0a89401e7c79adaf90) |
| [C] | **Merge** · Merged d0bf7ad5 into native D3D9 parity (document the Vulkan layer D3D9 AO and bloom path). | [76749e68](https://github.com/aphelion105/northlight/commit/76749e681331a102664713448d3464f5274800ef) |
| [C] | Documented the DXGI presentation setting for stock x64 Vulkan. | [bc95ab96](https://github.com/aphelion105/northlight/commit/bc95ab967b17dd11bd084b749ef2bd57c0562644) |
| [A] | Shipped the Windows x64 Vulkan installer with automatic DXGI setup. | [59b7668f](https://github.com/aphelion105/northlight/commit/59b7668fb21c2b33145d60f023475f5573dcc998) |
| [C] | Made the gameplay benchmark's layer settings check family-aware. | [14736caa](https://github.com/aphelion105/northlight/commit/14736caa78c3fd3f01311fec47fe58f9a8bb96b2) |
| [C] | Documented the full 0.4.1 release delta from the lepola beta. | [c76da7b2](https://github.com/aphelion105/northlight/commit/c76da7b2640be632634629cc6fdefc69915341e6) |
| [C] | Led the 0.4.1 release notes with player-visible changes. | [1bd61d70](https://github.com/aphelion105/northlight/commit/1bd61d7019e48768f99c74aae83ffee5aad22961) |
| [C] | Recognized x64 map activation and sky lighting across Epoch builds. | [0adfecff](https://github.com/aphelion105/northlight/commit/0adfecff05fa5855ea7b5698afe56522e446adc5) |
| [C] | Accepted Vulkan layer AO and bloom parity and removed the hand-ported path. | [28935f55](https://github.com/aphelion105/northlight/commit/28935f553ae6d41069c0326acc775d9b976d3875) |
| [C] | Renamed ao.ini to debug.ini to match the files purpose. | [eb81e661](https://github.com/aphelion105/northlight/commit/eb81e661b2323546e1390e72d7f97f7f8f65401f) |
| [A] | Added the implementation plan for matching D3D9 shadows in the Vulkan layer. | [6498245c](https://github.com/aphelion105/northlight/commit/6498245c186b8a33ee5f3deb03bbcad6aaaba2cc) |
| [C] | Gated Vulkan directional shadow controls and reassigned tree, sky and refresh settings. | [1ed76694](https://github.com/aphelion105/northlight/commit/1ed76694f56186eb6dc459df619e7924a14fc2d2) |
| [C] | Carried the directional shadow settings into the Vulkan layer behind the Shadows gate. | [b78b5250](https://github.com/aphelion105/northlight/commit/b78b5250dceff95ce5ff0e1ad2a9616cb0aebe43) |
| [C] | Applied Vulkan layer sun shadows after the pre-AO copy as D3D9 does. | [2bc6fd93](https://github.com/aphelion105/northlight/commit/2bc6fd93906c5a659e402ab8d4858c4ee5df9be3) |
| [C] | Read the client's shadow quality and applied Vulkan layer shadows only when it is off. | [17392965](https://github.com/aphelion105/northlight/commit/17392965c39af519dd2ac8c1d3b5377c056657f8) |
| [C] | Clarified when the Vulkan layer can take over native sun shadows and adjusted coverage. | [585c0d54](https://github.com/aphelion105/northlight/commit/585c0d541f0855400b2896dc4adbf6eb896d5a49) |
| [C] | Extracted the directional shadow refresh decision into a shared header. | [278d97da](https://github.com/aphelion105/northlight/commit/278d97dadb9b2d44a0428646562741c4e72a8e97) |
| [F] | Fixed native D3D9 HDR HUD shader admission. | [ee3c8397](https://github.com/aphelion105/northlight/commit/ee3c83977a5329b0a520278c86d628d178a00413) |
| [C] | Updated shadow wiring checks for shared refresh decisions. | [d49dd078](https://github.com/aphelion105/northlight/commit/d49dd078c9386586b175d0181950bb2f1b325f43) |
| [C] | Identified the shared cascade scheduling and selection code for Vulkan shadows. | [bfbb005a](https://github.com/aphelion105/northlight/commit/bfbb005a487876d797a26e9af0bcec2e69875ef4) |
| [C] | Matched Vulkan sun shadow cascade layout and refresh timing to D3D9. | [6ec49f6f](https://github.com/aphelion105/northlight/commit/6ec49f6f3a76a7e9f844b7cae8b3e12586ef3a88) |

### 2026-12-07

14 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Compiled D3D9's directional shadow HLSL into Vulkan layer SPIR-V. | [f313a30c](https://github.com/aphelion105/northlight/commit/f313a30c69d35f6c6aeefb45f914e0f6f548d846) |
| [C] | Updated the Vulkan shadow plan against the current source revision. | [63bbf79e](https://github.com/aphelion105/northlight/commit/63bbf79ea08bf6916f83e22b45d9352adbee72eb) |
| [C] | Used D3D9's shadow receiver for the Vulkan layer sun shadow. | [b92358f1](https://github.com/aphelion105/northlight/commit/b92358f1ed471b6bc3ab09ee6d722eea0121091b) |
| [C] | Crossfaded Vulkan layer sun shadows across direction steps as D3D9 does. | [90856b9d](https://github.com/aphelion105/northlight/commit/90856b9df828be3028fb7fbb86b1150bbdbf08d8) |
| [C] | Selected Vulkan layer actor shadow casters with D3D9's selection and CPU budget. | [b379048c](https://github.com/aphelion105/northlight/commit/b379048c99e6777bd25071e0dfe2b322cd5bdebe) |
| [A] | Added D3D9's actor detail shadow map to the Vulkan layer. | [8406274b](https://github.com/aphelion105/northlight/commit/8406274b5bc84b60cea3483fd45b92041359519c) |
| [A] | Classified rigid models as Vulkan shadow casters even below the usual draw size threshold. | [76658a4d](https://github.com/aphelion105/northlight/commit/76658a4ddb7b8d0fb12b7c88aa1e0c75a103dd21) |
| [C] | Stored RVA values inside a JSON file that lives next to `VkLayer_northlight.dll`, read on game start. | [7b96ae38](https://github.com/aphelion105/northlight/commit/7b96ae387ffb0205da0fade06fcfd9a99f074cdc) |
| [A] | Added a tool to locate shadow fields in updated x64 clients. | [720bbe89](https://github.com/aphelion105/northlight/commit/720bbe89cac50995641cca615d2a72af446c275f) |
| [C] | Loaded Vulkan layer terrain shadow casters out to the regional shadow range. | [ee12fb79](https://github.com/aphelion105/northlight/commit/ee12fb7914a5b2930a073d13913128bcffbe4c55) |
| [C] | Hid the stock terrain shadow in the Vulkan layer with a SPIR-V rewrite. | [1e17d38f](https://github.com/aphelion105/northlight/commit/1e17d38f376a5d81e9cdf5b0c27c4676a7ef3aa7) |
| [C] | Preserved world rain over water across renderers. | [8a097737](https://github.com/aphelion105/northlight/commit/8a097737a604d81654047c9bbdc59f5fd3110110) |
| [C] | Avoided redundant shader restores in fused D3D9 model draws. | [0c58c141](https://github.com/aphelion105/northlight/commit/0c58c14182b03172d5e3c12527d96202c71b92c3) |
| [C] | Filtered the client's blob shadow decal in the Vulkan layer as D3D9 does. | [eec0c68e](https://github.com/aphelion105/northlight/commit/eec0c68e1de6355c25c87991677ccb5782bdd2e8) |

### 2026-12-08

5 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Documented the investigation into distorted Vulkan geometry. | [0ca90cde](https://github.com/aphelion105/northlight/commit/0ca90cde49926c7616b2385a54e4ad69fadd3683) |
| [F] | Stabilized x86 D3D9 recovery and added a multi-map stress route. | [ec0e4338](https://github.com/aphelion105/northlight/commit/ec0e4338edb7fb274d62bdf7322950c0424c2270) |
| [A] | Added x64 client build 38ac28d5 to the supported build catalogue. | [70cab8dd](https://github.com/aphelion105/northlight/commit/70cab8dd4ea169c0c2f888f42eb0e11ac43bd227) |
| [A] | Registered WowClient64 build 8ec2bd42. | [86e1c306](https://github.com/aphelion105/northlight/commit/86e1c3067623eccad1b1c0f1971402cd106fe630) |
| [C] | Showed render backend in settings UI heading. | [f5183f6e](https://github.com/aphelion105/northlight/commit/f5183f6e0877c1c2032049568b3bb725fc633bf4) |

### 2026-12-09

4 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [A] | Added shadow control entries for builds 1eb7b8db and 5e3c4c06. | [4a197f9a](https://github.com/aphelion105/northlight/commit/4a197f9a975c7128ff86b11439a9c9010c6d08f2) |
| [A] | Registered x64 client build ed4af53a for shadow control. | [cd53c50c](https://github.com/aphelion105/northlight/commit/cd53c50cecfef09616eb9b14dee1f6e6b1c2c00a) |
| [R] | Removed obsolete client offsets from the shadow lookup code. | [55fb0600](https://github.com/aphelion105/northlight/commit/55fb0600c22eeadad4078beaa0ebe94a7f072af6) |
| [C] | Updated Vulkan packager script to delete old files prior to copying fresh ones into /out folder. | [636365b0](https://github.com/aphelion105/northlight/commit/636365b0172edccf0accabeabf0a010a4db06d43) |

### 2026-12-10

4 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Extracted worldBone into a D3D9-free shared header. | [b0b4b4d9](https://github.com/aphelion105/northlight/commit/b0b4b4d90757cfe3b8f506cdc427839a14ee7476) |
| [C] | Updated the Vulkan shadow plan and parity notes for shadows cast by rigid models. | [b1d847de](https://github.com/aphelion105/northlight/commit/b1d847de498609bbb139d4a4679604c5d98cd94c) |
| [C] | Covered the Vulkan layer shadow keys in the GPU harness and gameplay. | [3511fb1b](https://github.com/aphelion105/northlight/commit/3511fb1bf9c652e920e45c14bdf403d91a90d3bf) |
| [C] | Documented the D3D9-matched Vulkan layer shadow path. | [1db98441](https://github.com/aphelion105/northlight/commit/1db98441f21b11655b1625193c4d65d7eea521f9) |

### 2026-12-11

20 commits, including 5 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Used density-weighted zone fog colors for replayed effects on D3D9 and D3D11. | [60f8fdbf](https://github.com/aphelion105/northlight/commit/60f8fdbfe6f9e0e875f8040191babd66981010ba) |
| [A] | Added a regional Fog strength control for D3D9 and D3D11. | [9ce81c67](https://github.com/aphelion105/northlight/commit/9ce81c678ee7884cc0ed3d6b0e5aff97d6bce4c6) |
| [F] | Stopped effects from showing through fog. | [28f99ff2](https://github.com/aphelion105/northlight/commit/28f99ff278afd9a1cb0359326302320e52371727) |
| [A] | Added shadow control offsets for build f45a6bc3. | [375650fa](https://github.com/aphelion105/northlight/commit/375650fad726eafbb61c80f5d833dffb70af17cf) |
| [R] | Removed celestial halo visibility passes across renderers. | [a016633f](https://github.com/aphelion105/northlight/commit/a016633f4ee6d76ba99989d2816e81be54897cf0) |
| [C] | **Merge** · PR #60 to remove celestial halo visibility passes across renderers. | [0bc7a584](https://github.com/aphelion105/northlight/commit/0bc7a584710e4bfe888d0b5085701153322fc117) |
| [C] | Raised ArenaBudget in tideglass_static_mirror_state.h:10 from 64 MiB to 192 MiB after Dalaran testing. | [b9b72644](https://github.com/aphelion105/northlight/commit/b9b72644eb8ec490ef318c45c96cd6228e40d28f) |
| [C] | Documented first-launch benchmark setup and Vulkan shadow verification. | [83df5732](https://github.com/aphelion105/northlight/commit/83df5732836288a572b65eb4da02903269f05867) |
| [C] | Warmed renderer shaders and reduced native D3D9 queue stalls. | [a3c290dd](https://github.com/aphelion105/northlight/commit/a3c290dd008b53e28abc379561d89a09266c5203) |
| [C] | **Merge** · Merged 83df5732 into backend warmup and D3D9 stalls (documented first-launch benchmark setup and Vulkan shadow verification). | [b3541709](https://github.com/aphelion105/northlight/commit/b35417096e64eb3cea997b26e98f6384d595880d) |
| [C] | Checked depth-aware Vulkan solar veil in the GPU fixture. | [9c4b5ce3](https://github.com/aphelion105/northlight/commit/9c4b5ce39d3ce8b2044c639c2507ce967c112011) |
| [C] | **Merge** · PR #61 to warm renderer shaders and reduce native D3D9 queue stalls. | [bfaac406](https://github.com/aphelion105/northlight/commit/bfaac406ac13b7030c07eb872a3e167f200f6468) |
| [C] | Enabled the Vulkan shadow family and updated the shadow compatibility notes. | [fca72e17](https://github.com/aphelion105/northlight/commit/fca72e1781fa9dea5fbc77a838b4e4eb61452fca) |
| [C] | Accepted Vulkan layer directional shadow parity. | [9cf74cba](https://github.com/aphelion105/northlight/commit/9cf74cba0004159233b8738409a4c437adb3178c) |
| [C] | Split indirect actor draws per sub-draw into the actor detail map. | [cf88fdd0](https://github.com/aphelion105/northlight/commit/cf88fdd094b08c8fb995f85171ab6123e22e325f) |
| [C] | Logged D3D9 material capture outcomes for selected shader pairs. | [37fdabeb](https://github.com/aphelion105/northlight/commit/37fdabebf6805934870f59164852dc67eeea003f) |
| [C] | **Merge** · PR #62 to log D3D9 material capture outcomes for selected shader pairs. | [12b68495](https://github.com/aphelion105/northlight/commit/12b684956a7acc8b72ce7ac24418f0289a40742f) |
| [F] | Fixed failing test due to inability of test to handle x64 executable. | [34d367f5](https://github.com/aphelion105/northlight/commit/34d367f526e459b1f3864d44dfbd2089814f7e72) |
| [C] | **Merge** · Merged 12b68495 into the working branch (log D3D9 material capture outcomes for selected shader pairs). | [66a68c72](https://github.com/aphelion105/northlight/commit/66a68c72688293f9cc199aa235cbf02d810d00fb) |
| [A] | Added Vulkan implementation plans for indirect lighting and screen weather. | [32433714](https://github.com/aphelion105/northlight/commit/324337143d7672ecff2b4eb4b795e2e2146b1f2b) |

### 2026-12-12

43 commits, including 14 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Optimized frame submission, geometry reuse and effect preparation across renderers. | [cf41165e](https://github.com/aphelion105/northlight/commit/cf41165e8f2c6342a4626c78d5ea1379a92622c7) |
| [C] | Decoupled sky, cloud and weather inputs from unrelated effect switches. | [c3bf74a2](https://github.com/aphelion105/northlight/commit/c3bf74a2ca69f74ea0145e6f9b52b55b32b7e3f2) |
| [C] | **Merge** · PR #63 to reduce frame submission stalls and decouple sky effects across Northlight renderers. | [e843d3a7](https://github.com/aphelion105/northlight/commit/e843d3a7b56259085ac3e29ce7c5e409e9300382) |
| [C] | Updated the light history design and source references in the Vulkan GI plan. | [cd1db185](https://github.com/aphelion105/northlight/commit/cd1db185c6983f4161564e5a10dc26e5039135f9) |
| [C] | Documented local shadow shader inputs and outputs for the Vulkan lighting port. | [b022a169](https://github.com/aphelion105/northlight/commit/b022a169419c82803dbdbb8b5105c43ac2f03fa5) |
| [F] | Restored the MoreLight classifier required by stock Vulkan shader preparation. | [cd15aa6d](https://github.com/aphelion105/northlight/commit/cd15aa6d1970ef9ad885373f0167f0a27617aabd) |
| [C] | Skipped empty celestial terrain masks and shared the receiver lighting check. | [bf2d580e](https://github.com/aphelion105/northlight/commit/bf2d580e9724c1291089ee7cfc12714b43cb701e) |
| [C] | Covered native shadow page appends and pooled D3D9 frame fences. | [cc76a37f](https://github.com/aphelion105/northlight/commit/cc76a37fe51e7b339f153bc9cd1f3c447ba0ec9d) |
| [C] | Drove x64 weather lenses from verified client precipitation across D3D9, D3D11 and Vulkan. | [cea20a8e](https://github.com/aphelion105/northlight/commit/cea20a8e6d9a906c97a1ffb9f0e20b2a66bf2707) |
| [C] | Split the Vulkan lighting and GI settings into independently controlled groups. | [6075cad0](https://github.com/aphelion105/northlight/commit/6075cad0ba038ed823ffafe4f4e700f9eefe7bec) |
| [C] | **Merge** · Merged updated main and retained Vulkan lighting gates alongside weather lenses. | [8e1bfffe](https://github.com/aphelion105/northlight/commit/8e1bfffea62aceb91697b87fb25943eda187cedc) |
| [C] | **Merge** · PR #64 to restore rain, snow and sand lens effects on x64 clients. | [c1838015](https://github.com/aphelion105/northlight/commit/c18380156e878135e980e9c13d78558c59b4e96f) |
| [C] | **Merge** · Integrated the stock Vulkan classifier, lazy celestial masks and D3D9 regression coverage. | [49991e7c](https://github.com/aphelion105/northlight/commit/49991e7c9e93fb6fe9d37da03c1a9f90ce16d5e7) |
| [F] | Corrected the draw gate test and documented how to identify a stale x86 renderer DLL. | [d11c7a6d](https://github.com/aphelion105/northlight/commit/d11c7a6dd950a4d91e560f479b5d4763d6563943) |
| [C] | Updated plan to reflect changes to screen weather effect changes. | [a10539bc](https://github.com/aphelion105/northlight/commit/a10539bc347ec6889417134e33e469e435b70020) |
| [C] | **Merge** · PR #65 to restore stock Vulkan shader classification and skip empty D3D9 terrain masks. | [4185f574](https://github.com/aphelion105/northlight/commit/4185f5746219ed2dbc6dd7b99a9aa2e455931ddd) |
| [C] | Reported D3D11 fog GPU timings and compared tiled fog captures. | [b8be4f49](https://github.com/aphelion105/northlight/commit/b8be4f49be8dfde197e77395a712e2b99fb2c361) |
| [C] | **Merge** · PR #66 to profile D3D11 fog and compare tiled fog captures in the gameplay benchmark. | [314274e2](https://github.com/aphelion105/northlight/commit/314274e2a008147de9e185a8436ab47e906dcde0) |
| [C] | Profiled the D3D11 MSAA color chain and exposed the copy-path control. | [af0f1215](https://github.com/aphelion105/northlight/commit/af0f1215a9a9a06364278c214792816c80aea461) |
| [C] | **Merge** · PR #67 to profile the D3D11 MSAA color chain in gameplay benchmarks. | [efa66189](https://github.com/aphelion105/northlight/commit/efa661896f37f3cc2a5c3a638955622f03bf8177) |
| [C] | Generalized shader binding rewrites for cube samplers and Vulkan lighting shaders. | [e555d70a](https://github.com/aphelion105/northlight/commit/e555d70ae5d2a7041fda9518670bb4d5a97066b0) |
| [C] | **Merge** · Merged efa66189 into the working branch (profile the D3D11 MSAA color chain in gameplay benchmarks). | [4ef788f5](https://github.com/aphelion105/northlight/commit/4ef788f514e6fa9f9c4cb2d7d606dcb508ce0730) |
| [C] | Calibrated targeted x64 DXVK shader intervals against QPC in profiling builds. | [6ed8f02b](https://github.com/aphelion105/northlight/commit/6ed8f02b704efddffa331b9545a2359eb39b74fb) |
| [C] | **Merge** · PR #68 to calibrate targeted DXVK shader intervals in x64 profiling builds. | [0e229c24](https://github.com/aphelion105/northlight/commit/0e229c241118e3cd9f4cb5574ee3f7d486d7652d) |
| [A] | Built the Vulkan light list from the world cache and shared light tracker. | [02b9caf0](https://github.com/aphelion105/northlight/commit/02b9caf0ab74dbaadc4b240bb9b6c36a827332e4) |
| [C] | Aligned 0.4.1 release notes and commit index with the December 8 packages. | [7fe70a82](https://github.com/aphelion105/northlight/commit/7fe70a8279503dee126b714351dd324b7df41c13) |
| [C] | **Merge** · PR #69 to align the 0.4.1 release documentation with the published archives. | [342c65d4](https://github.com/aphelion105/northlight/commit/342c65d4eee41d28334540661df526c7313bee51) |
| [F] | Fixed D3D9 Reset and preserved shadow and GI rendering under x86 memory pressure. | [82cba0af](https://github.com/aphelion105/northlight/commit/82cba0af63aac745d72a568572536a1b319376b0) |
| [C] | **Merge** · PR #70 to fix native D3D9 Reset and preserve x86 shadows and GI under memory pressure. | [0e448090](https://github.com/aphelion105/northlight/commit/0e4480902f2f06437946246c0edc70d8ddad7af8) |
| [A] | Added the Vulkan lighting buffer and WorldGI pass. | [55759cd1](https://github.com/aphelion105/northlight/commit/55759cd173214768eeb0a18f30a01c9fa2278aa3) |
| [F] | Selected a 32-bit D3D9 backend for the Windows lamp constant GPU test. | [27b613d4](https://github.com/aphelion105/northlight/commit/27b613d4052b42cbc63d6efbc1422536f6a0eacc) |
| [C] | Documented all 62 commits in the December 12 Northlight 0.4.1 rebuild. | [44009fbb](https://github.com/aphelion105/northlight/commit/44009fbb80677345118f14fa8ee9602a4395dbca) |
| [C] | Explained Scene Warm-up on Windows and how to cancel it. | [c393d9d9](https://github.com/aphelion105/northlight/commit/c393d9d90ba4fce5824127b2bc5652def16b6ce5) |
| [C] | **Merge** · PR #71 to refresh the 0.4.1 changelog and release notes for the December 12 builds. | [ec904214](https://github.com/aphelion105/northlight/commit/ec90421466c200b975e8bdc6fc94d258881b558a) |
| [R] | Removed the Scene Warm-up camera sweep and cleaned up unmodified files on upgrade. | [5cde0c57](https://github.com/aphelion105/northlight/commit/5cde0c57fa0f5424228ca32a9f88c881f7bb8ac2) |
| [C] | Updated the 0.4.1 release notes for the removal of Scene Warm-up. | [650910c2](https://github.com/aphelion105/northlight/commit/650910c28671bd7cf451b5dea33261343c0cd8ac) |
| [C] | **Merge** · PR #72 to remove the Scene Warm-up camera sweep from 0.4.1. | [2367ccae](https://github.com/aphelion105/northlight/commit/2367ccae269091b7b136bf0872c8c92defdabdc5) |
| [A] | Added Vulkan lamp history, surface classification and lighting diagnostics. | [ebda092a](https://github.com/aphelion105/northlight/commit/ebda092ab4854d9ea41eaf5a4304def854a9e730) |
| [C] | Shared the Index settings menu across Northlight backends. | [43017b7e](https://github.com/aphelion105/northlight/commit/43017b7eb11bca1b5eca516375555740ab73ef99) |
| [C] | **Merge** · PR #73 to share the Index settings menu across Northlight backends. | [63befd72](https://github.com/aphelion105/northlight/commit/63befd725c0e6ded64222ef37d6609aa1d297aa5) |
| [C] | Updated the renderer diagnostics audit and ran both diagnostic checks in CI. | [439a8d45](https://github.com/aphelion105/northlight/commit/439a8d453e8a7d82449ff4c306367c01b2024432) |
| [C] | Blended distant terrain into the night sky and stabilized shadows and materials across renderers. | [668f1800](https://github.com/aphelion105/northlight/commit/668f18000324ba538b8f7d932185b76673ba13fa) |
| [C] | Included the shared sky conversion in the background ordering fixture. | [2e8125f5](https://github.com/aphelion105/northlight/commit/2e8125f5508d60a3ab11a795933242144a52b003) |

### 2026-12-13

28 commits, including 8 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Used visible disc energy for probe bounce independently of the shadow fade. | [51476757](https://github.com/aphelion105/northlight/commit/514767572b4e423403a65953fbb94d33e6a5a866) |
| [C] | Covered persisted material dimensions and rejected mismatched completed maps. | [d70de698](https://github.com/aphelion105/northlight/commit/d70de69812c0329db42e45c62fce3ea150ef7ec1) |
| [C] | **Merge** · PR #74 to blend distant terrain across renderers and stabilize night lighting and materials. | [5b6befcc](https://github.com/aphelion105/northlight/commit/5b6befcc8aaf910c4f9bda5fa9e06444e9bbb55e) |
| [C] | Updated the implementation plan and handoff for Vulkan lighting and GI. | [abf8a4ca](https://github.com/aphelion105/northlight/commit/abf8a4cabbbfac9341926b78def3ecf86ca1c1e3) |
| [A] | Added Vulkan equipment lights and shared the point shadow schedule. | [283c36dc](https://github.com/aphelion105/northlight/commit/283c36dc9b8b0eed4aa8d148960a350e64843fb1) |
| [A] | Added Vulkan shadow cubes for local lamps and connected them to the lighting pass. | [cbc69ff3](https://github.com/aphelion105/northlight/commit/cbc69ff33235cee8818274370607add9f025d25f) |
| [C] | Shared wide bloom across renderers and smoothed diagonal highlights. | [ada7b169](https://github.com/aphelion105/northlight/commit/ada7b1698f7e17837fe90b043208c4c3bef608b0) |
| [C] | **Merge** · PR #75 to share wide bloom across renderers and smooth diagonal highlights. | [5c5e6ef3](https://github.com/aphelion105/northlight/commit/5c5e6ef32d0cae590634224e5a4b102bb29e6476) |
| [C] | Shared HDR, exposure adaptation and horizon haze across renderers. | [4e75367a](https://github.com/aphelion105/northlight/commit/4e75367a2a8c3b4dbcc4e2e00f28a1c9ec818704) |
| [C] | **Merge** · PR #76 to share HDR, automatic exposure and horizon haze across renderers. | [17085df4](https://github.com/aphelion105/northlight/commit/17085df41ec05741cc6eea17729eb5775b8d02e1) |
| [A] | Added Vulkan probe atlas lighting with a shared grid layout and asynchronous solver. | [8a360997](https://github.com/aphelion105/northlight/commit/8a360997319877218b7ef6ba2be99a465bff21f6) |
| [C] | Shared camera motion and particle packing for rain, snow and sand. | [b1ba7d8d](https://github.com/aphelion105/northlight/commit/b1ba7d8d7879c0923505ea271b54613ef6c4b25b) |
| [C] | **Merge** · PR #77 to make rain, snow and blowing sand respond to camera motion. | [96d16d94](https://github.com/aphelion105/northlight/commit/96d16d948353608640b159bbfcfb05a943dfefd6) |
| [C] | Documented tests for probe grid sizing, movement and solve order. | [8ac1fa23](https://github.com/aphelion105/northlight/commit/8ac1fa237f4b2e29c0b6735bc895e396a5d48c9b) |
| [C] | Shared effect calibration, atmosphere, glare and underwater lighting across renderer hosts. | [ef89bf92](https://github.com/aphelion105/northlight/commit/ef89bf92d2caeb744cbd687a0dfc302d6c3e1a7a) |
| [C] | Checked shared contact rows and current lamp and displacement payloads. | [71349681](https://github.com/aphelion105/northlight/commit/713496814ffd5db9d00cbbbf4192248d0d78844a) |
| [C] | Reused the shared HDR transfer for Vulkan lighting, fog and materials. | [0ea36124](https://github.com/aphelion105/northlight/commit/0ea3612427e02695af80d24f8c070acf2415bd84) |
| [C] | **Merge** · PR #78 to share effect parameters and shader colour transfer across rendering backends. | [1bd7c260](https://github.com/aphelion105/northlight/commit/1bd7c26018cd045ff8375b380a05ff269966f5e4) |
| [C] | Allowed GPU tests to use x64 or x86 DXVK libraries. | [73727ffa](https://github.com/aphelion105/northlight/commit/73727ffad357ad060a8ef5c4bf40c5674ab6ff8b) |
| [C] | Shared fixture builds across GPU tests and updated the test runner to reduce rebuilds. | [9878d988](https://github.com/aphelion105/northlight/commit/9878d9883cedc47a8832f41883500f7f750a9557) |
| [A] | Registered build 6a7660ad in the Vulkan shadow control catalogue. | [0066934e](https://github.com/aphelion105/northlight/commit/0066934e1a4312439cb227b97dfc67e5964dfbc0) |
| [C] | Flagged the unstable directional GPU test and limited the composite test wait to ten seconds. | [2ae4e954](https://github.com/aphelion105/northlight/commit/2ae4e954252eedbbf57200cad14b700114a8d621) |
| [C] | Shared incremental probe uploads across renderers and reused D3D9 draw captures. | [0eae1ca0](https://github.com/aphelion105/northlight/commit/0eae1ca0999650d5158ff1af13eb8632f894b59d) |
| [C] | **Merge** · PR #79 to share incremental GI uploads across backends and reuse D3D9 draw captures. | [822e2d6c](https://github.com/aphelion105/northlight/commit/822e2d6cf7fd2fdfd5346d92a45e370a1f013ed6) |
| [C] | Refreshed Northlight 0.4.1 notes, download guide and changelog for the December 13 packages. | [49d2cb9c](https://github.com/aphelion105/northlight/commit/49d2cb9c2075ec3f37ef399e049d7026723cdd6c) |
| [C] | **Merge** · PR #80 to refresh the 0.4.1 release page and changelog for December 13. | [b89b71f4](https://github.com/aphelion105/northlight/commit/b89b71f4d5c5520aeb041383466d145aa304fe22) |
| [F] | Fixed Vulkan layer shadows disappearing based on camera angle. | [2d65a8de](https://github.com/aphelion105/northlight/commit/2d65a8dece7d8e1a3136d3a64472ec1d4c3e6003) |
| [C] | **Merge** · Merged b89b71f4 into the working branch (refresh the 0.4.1 release page and changelog for December 13). | [973b46e8](https://github.com/aphelion105/northlight/commit/973b46e8830d2c2868dce518208dc8adf49a9bb4) |

### 2026-12-14

41 commits, including 6 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reused tracked geometry and normal targets on native x86 D3D9. | [c289eeb1](https://github.com/aphelion105/northlight/commit/c289eeb112bfd5908e8022dbf0eefe91e48f2d60) |
| [C] | Covered terrain normal routing and shader table reset in capture tests. | [6debe86d](https://github.com/aphelion105/northlight/commit/6debe86d356a98e11780c735e51bf6d6844f2ad6) |
| [C] | **Merge** · PR #81 to reduce capture, shadow replay and effects work on native x86 D3D9. | [7f4a5d5e](https://github.com/aphelion105/northlight/commit/7f4a5d5e111a1806dfd26450bafe1dd876eb8d60) |
| [C] | Refreshed 0.4.1 notes with verified 4K performance and Vulkan shadow fixes. | [10b44910](https://github.com/aphelion105/northlight/commit/10b449107bc25cbe35f291fed07e7a2ea44ffbdc) |
| [C] | **Merge** · PR #82 to refresh 0.4.1 downloads, changelog and 4K measurements for December 14. | [b22f263d](https://github.com/aphelion105/northlight/commit/b22f263d0252e9061046f52485293f486bbb353d) |
| [R] | Removed the obsolete PowerShell launcher example from the Vulkan build guide. | [149203b1](https://github.com/aphelion105/northlight/commit/149203b1cb3f2ba687af0b9511f7c8511c0d001a) |
| [A] | Added documentation for WowClient64.exe internal mechanics. | [a8ca1e7d](https://github.com/aphelion105/northlight/commit/a8ca1e7d1d643d4fcf0fa1e3daab32a8c7d79c6b) |
| [C] | Hardened x64 build script against a corrupt zig cache. | [24e4e44f](https://github.com/aphelion105/northlight/commit/24e4e44fb56d8d42269692863bd1a54862b9ffe2) |
| [C] | Recorded the status of probe uploads and the deferred spell and particle lighting work. | [7320ff5c](https://github.com/aphelion105/northlight/commit/7320ff5c0fa27e3d13a35cdf6b18842655a75b80) |
| [A] | Registered the stale renderer link cache test in test discovery. | [5c5da7fd](https://github.com/aphelion105/northlight/commit/5c5da7fd7ebf21493659ad9a61ae0a1f816e3cdb) |
| [C] | Updated git workflow to check for new tests prior to running the `source` suite. | [bca3a7e8](https://github.com/aphelion105/northlight/commit/bca3a7e8b285b0d20ba2e7687eb82627c810f4a8) |
| [F] | Restored Tideglass on native D3D9 and reduced x86 capture, upload and lighting costs. | [0f69e69a](https://github.com/aphelion105/northlight/commit/0f69e69ae09554103c85765923786afc37674ede) |
| [C] | **Merge** · PR #83 to restore native D3D9 water and reduce x86 rendering costs. | [fb9851da](https://github.com/aphelion105/northlight/commit/fb9851daadfd342ce0b785ef808c3a9e6021b6e9) |
| [C] | Refreshed 0.4.1 with native D3D9 water coverage and Windows package measurements. | [71326a71](https://github.com/aphelion105/northlight/commit/71326a71212239c2a80b217f8badc455b56f5684) |
| [C] | **Merge** · PR #84 to update 0.4.1 release notes with water coverage and verified Windows ZIP results. | [205ebdaa](https://github.com/aphelion105/northlight/commit/205ebdaa68207614fa4c9a656e2dd2daaf055599) |
| [A] | Added dynamic probes at character positions, benchmark evidence and GPU tests for Vulkan GI. | [1d1f2995](https://github.com/aphelion105/northlight/commit/1d1f299584c46ca17df752cc954361160308beaf) |
| [C] | Updated the implementation record for Vulkan lights and indirect illumination. | [bc13e8b7](https://github.com/aphelion105/northlight/commit/bc13e8b74264dc684682a75f5d56eeda45db3cb3) |
| [C] | Compiled independent test fixtures in parallel and protected shared counters. | [a7a87618](https://github.com/aphelion105/northlight/commit/a7a876182622f75bcde7f43e34734a0a9959af89) |
| [C] | Recorded time taken to complete test suite run. | [7f1434b0](https://github.com/aphelion105/northlight/commit/7f1434b0a35a52ccd4da262e81a0d70983acb56b) |
| [A] | Added a progress report every 30 seconds for tests that are still running. | [9e7ba9e8](https://github.com/aphelion105/northlight/commit/9e7ba9e8077ea41094ae0aeca5b6875798abab39) |
| [C] | Serialized shared Vulkan point-shadow geometry builds across lamp workers. | [c583eca1](https://github.com/aphelion105/northlight/commit/c583eca167353ff0a1a9cb8ed9492674df31e79f) |
| [C] | Reported Vulkan GI activity on the first upload with valid probes. | [cbd6df59](https://github.com/aphelion105/northlight/commit/cbd6df59599f6dc33cb9df53115017be324f32db) |
| [C] | **Merge** · PR #85 to fix concurrent point-shadow cache eviction in the Vulkan layer. | [4dd7c6cf](https://github.com/aphelion105/northlight/commit/4dd7c6cf165ea2087a65d5ad355151dcccc21f7c) |
| [C] | Refreshed 0.4.1 with Vulkan lighting fixes and native D3D9 compatibility results. | [64fd867f](https://github.com/aphelion105/northlight/commit/64fd867f277e85964aca1648b5f8b2e37eed3db4) |
| [C] | **Merge** · PR #86 to refresh 0.4.1 release notes and changelog for the Vulkan lighting update. | [01b96c34](https://github.com/aphelion105/northlight/commit/01b96c34c368dcb1e640418be7bb8035ba79cd1e) |
| [C] | Profiled Dalaran visibility and reduced repeated actor and light work. | [3a148760](https://github.com/aphelion105/northlight/commit/3a148760d0b8d4bf88e24762f9e9b6b5967f74b3) |
| [F] | Excluded occlusion queries from mask replay to prevent camera-dependent dropouts. | [5b950ca7](https://github.com/aphelion105/northlight/commit/5b950ca70597c2f1aae0f2d3d03259dabd54e674) |
| [C] | Verified grouped occlusion against current poses and captured Dalaran frame sequences. | [f8ad9a5d](https://github.com/aphelion105/northlight/commit/f8ad9a5d1cc6c3b928d43cbb2efdd3df1728b256) |
| [C] | Evaluated grouped visibility before material capture and isolated the cost of early rejection. | [ba7d9482](https://github.com/aphelion105/northlight/commit/ba7d9482881b418d1204b61dad64ed239c4ce54b) |
| [F] | Kept shop sign shadows visible off screen by caching server-spawned models. | [031d87f2](https://github.com/aphelion105/northlight/commit/031d87f29ced59fe5459c3e1159357a2cac2f26e) |
| [C] | Tested early camera rejection at indexed submission and reused current pose palettes. | [6514146a](https://github.com/aphelion105/northlight/commit/6514146a7d9e3941d6bea0231094126f2f4ff6d5) |
| [C] | Tested conservative light and shadow culling and compared Dalaran replay costs with Forever. | [b0e812a1](https://github.com/aphelion105/northlight/commit/b0e812a14596bc0cb115645fbf9d8a39a64acd0d) |
| [C] | Documented the different lighting row order for buildings and models and clarified the settings gate. | [3fea7ce4](https://github.com/aphelion105/northlight/commit/3fea7ce45050b91194b98a689ab949424be2c9fe) |
| [C] | Profiled offscreen Dalaran query packing and shared verified pose bounds with shadow replay. | [b82cf797](https://github.com/aphelion105/northlight/commit/b82cf797dc096cf48b73b54ada3a59caddef5c41) |
| [C] | Audited early M2 material refusal and compared matched offscreen Dalaran intervals. | [d872cbb9](https://github.com/aphelion105/northlight/commit/d872cbb9e21e4812fac4af6d04c0c17461266159) |
| [C] | Shared exact M2 pose intervals with shadow replay in the offscreen x86 profiler. | [fb0fa910](https://github.com/aphelion105/northlight/commit/fb0fa91013cd4e08aedc25dd07a37353f6de2ac6) |
| [C] | Checked that M2 pose telemetry requires an explicit private profiling run. | [1f58f2fb](https://github.com/aphelion105/northlight/commit/1f58f2fb62045a88aa10e1e183407b21bf7082ae) |
| [C] | Enabled Vulkan lights and indirect illumination and marked their D3D9 parity as approximate. | [04029ed9](https://github.com/aphelion105/northlight/commit/04029ed901fa9fe1f8deac11a6786496a7fbcdad) |
| [C] | Packed ordered opaque M2 shadow casters with live palettes in the x86 profiler. | [354e3771](https://github.com/aphelion105/northlight/commit/354e37717ee9afb6c27927044b18464abb265aa5) |
| [C] | Audited both fresh buffers in each immutable M2 shadow page. | [64ac9251](https://github.com/aphelion105/northlight/commit/64ac925179f8a0e45cdbd17fc630a4a2bb0fdc64) |
| [C] | Measured stable indexed runs beyond fused materials on private native D3D9. | [e4c32d66](https://github.com/aphelion105/northlight/commit/e4c32d664e5312a4c58ff5dae35a6e3764b0d2b9) |

### 2026-12-15

49 commits, including 5 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Packed weighted M2 shadow casters with bounded live palettes in the private x86 profiler. | [ea4ea358](https://github.com/aphelion105/northlight/commit/ea4ea358eaf13e45051cc4490c0d240383c8e5bb) |
| [C] | Grouped native crowd queries in world depth and audited combined visibility and pose reuse. | [1dcefe1e](https://github.com/aphelion105/northlight/commit/1dcefe1e3e3de76b814c3fefbac22cf28a56527a) |
| [C] | Audited an opaque model submission path in the private x86 D3D9 profiler. | [3691aed0](https://github.com/aphelion105/northlight/commit/3691aed0e3d82806f79bac6a5f9a366091351780) |
| [C] | Overlapped ambient occlusion and shadow preparation in dense native x86 frames. | [588c1519](https://github.com/aphelion105/northlight/commit/588c151947baa39b88652aec6aa3eea76adedaaf) |
| [C] | Exercised both EVENT mailbox gates in the negative control and condensed successful runs. | [9d1f8f7f](https://github.com/aphelion105/northlight/commit/9d1f8f7f857ce5d9b6bb1acbd385b40220f5078c) |
| [C] | Submitted guarded opaque model draws directly on streamed native x86. | [3c3bc68b](https://github.com/aphelion105/northlight/commit/3c3bc68b9419130ad4dccc8a622341fb9105a9b3) |
| [C] | **Merge** · Merged 04029ed9 into dalaran crowd128 (enabled Vulkan lights and indirect illumination and marked their D3D9 parity as approximate). | [f9c7bae7](https://github.com/aphelion105/northlight/commit/f9c7bae71dd66ec040c96c5b747d1d8acc19ae68) |
| [C] | Checked local light and canopy ordering across direct and fallback submissions. | [2fd3223f](https://github.com/aphelion105/northlight/commit/2fd3223f7612afc2887ff842625990af53d0e71e) |
| [C] | Started current-pose shadow bounds at predicted capture completion on native x86. | [ec7cf364](https://github.com/aphelion105/northlight/commit/ec7cf364a417fc7e40ebe4d74522077dccd0712c) |
| [C] | Verified self priority fallback and shadow job cancellation before regather. | [f8e9248f](https://github.com/aphelion105/northlight/commit/f8e9248fd1fa9cf7a4c0e1464f5a67d3c778e2b9) |
| [C] | Shared native x86 capture admission across materials, hybrid normals and world shadows. | [02fa3cab](https://github.com/aphelion105/northlight/commit/02fa3cabd660e2b4b8a8e96b932f944cdaf108ee) |
| [C] | Overlapped native x86 actor shadow selection with the remaining scene draws. | [73bb7352](https://github.com/aphelion105/northlight/commit/73bb7352732399587c6eca8a9fad3def9d905f65) |
| [C] | Skipped local receiver work for unchanged native model light banks. | [c8bf2319](https://github.com/aphelion105/northlight/commit/c8bf23190b639a761d71fa697418cde841504b3d) |
| [C] | Routed opaque native world triangles after shadow and normal capture. | [affc6d13](https://github.com/aphelion105/northlight/commit/affc6d13d728da7ef473338353758befd0078012) |
| [C] | Excluded temporary renderer linker outputs from test input snapshots. | [37e97e40](https://github.com/aphelion105/northlight/commit/37e97e4087c8f4e005ae3a5c34abbd65117d0f3f) |
| [C] | Retained model shader bindings across opaque draws and accounted for deferred spells. | [eabd2f48](https://github.com/aphelion105/northlight/commit/eabd2f48eb129009d5aa4676a99d86a08111de42) |
| [C] | Skipped unused material and local light setup for read-only native layers. | [85b291b5](https://github.com/aphelion105/northlight/commit/85b291b5d4727c9059295363f14675983139ab2b) |
| [C] | Checked the overlay shader handoff across all capture admission cases. | [8afdfdd8](https://github.com/aphelion105/northlight/commit/8afdfdd8143abf5aff4b225caa449824185cef8e) |
| [C] | Isolated native x86 private desktop timing from per-draw profiling code. | [3e1fa489](https://github.com/aphelion105/northlight/commit/3e1fa489c019c97eca749e32c7217a52eae8a393) |
| [C] | Reused unchanged native model light and stencil decisions across sections. | [1ab4d1ca](https://github.com/aphelion105/northlight/commit/1ab4d1ca6af2f89f33a6a769eff7823c238213ae) |
| [C] | Deferred refused M2 material geometry until shadow or normal admission. | [394e9f0c](https://github.com/aphelion105/northlight/commit/394e9f0cd430ee7c40847389325e96eaf3cf2ccf) |
| [C] | Kept nested mirror checks inline on D3D9 draws. | [f7257493](https://github.com/aphelion105/northlight/commit/f72574937a64ffea6150808b3f78d8169b430051) |
| [A] | Added PDB check to AGENTS.md. | [4d5035d8](https://github.com/aphelion105/northlight/commit/4d5035d8ca6ff8f7572edbdbc235ecf987c3fa69) |
| [C] | Documented how to inspect x64 client debug symbols. | [8abca2f2](https://github.com/aphelion105/northlight/commit/8abca2f2a4d5cd64d1fab8eb73293114c88b7a3e) |
| [A] | Shared weather texture recognition and added Vulkan tracking for menu backdrops and lens weather. | [2dd6c177](https://github.com/aphelion105/northlight/commit/2dd6c177f16910046884f28d90fa5ab2be8007ca) |
| [C] | Skipped unchanged interiors of native x86 vertex constant uploads. | [bc14ba6e](https://github.com/aphelion105/northlight/commit/bc14ba6e45caa5a8e4c9c3ae561352807086a96f) |
| [C] | Measured native upload batching, replay grouping and Dalaran lighting costs. | [b1dc2173](https://github.com/aphelion105/northlight/commit/b1dc2173755125e34bf12b628f91364658c1b944) |
| [C] | Grouped published native D3D9 draw commands without delaying query or retirement boundaries. | [d10264d1](https://github.com/aphelion105/northlight/commit/d10264d19af76fb946c5dc0fb08677f1b4bd7eb9) |
| [C] | Recorded offscreen Dalaran timings for native draw groups. | [79e4f8e2](https://github.com/aphelion105/northlight/commit/79e4f8e26c6e4b8d68e413121255ccb420eadb71) |
| [C] | Consolidated x64 debug symbol notes and agent instructions. | [efc183bc](https://github.com/aphelion105/northlight/commit/efc183bc86a89c91ac14e79a533acd75908a7929) |
| [C] | **Merge** · Merged 2dd6c177 into dalaran crowd128 (shared weather texture recognition and added Vulkan tracking for menu backdrops and lens weather). | [ca47820d](https://github.com/aphelion105/northlight/commit/ca47820dbd7a4bc11fb4a3b9b44dd7a17b0e760a) |
| [C] | Updated Vulkan client references and the symbol query tool. | [38e92595](https://github.com/aphelion105/northlight/commit/38e92595f9a3e8ae02585619a10e44cb6e1244a4) |
| [C] | **Merge** · Merged 38e92595 into dalaran crowd128 (updated Vulkan client references and the symbol query tool). | [b683c985](https://github.com/aphelion105/northlight/commit/b683c985ba0ee413481dcb707ab9331a73d18452) |
| [C] | Shared streamed draw admission, model lighting and shadow recovery across D3D9 runtimes. | [8f6eca74](https://github.com/aphelion105/northlight/commit/8f6eca74eb8f056d6e8957568c023087bb172500) |
| [C] | Planned Vulkan actor replay once per pass and measured recovery across native and layer builds. | [094d2739](https://github.com/aphelion105/northlight/commit/094d2739b59ef22fc3c8cf38972e7d751fa92c01) |
| [C] | Batched verified D3D11 actor shadows in 32-light views and preserved casters behind lava. | [06802168](https://github.com/aphelion105/northlight/commit/0680216855b8e9fdc5cb5cbef580f5265a9b7e2e) |
| [C] | Rejected unrelated Vulkan uploads before hashing menu and weather textures. | [f3729a15](https://github.com/aphelion105/northlight/commit/f3729a15d4b7984aa727556764c0eab5fe0af4e3) |
| [C] | Required late GI and shadow evidence in strict Dalaran runs on every host. | [747cf704](https://github.com/aphelion105/northlight/commit/747cf7041ca61931f36f0eaa51a9acbf7980407a) |
| [A] | Registered x64 client builds 8e5963e3 and 01d6d177. | [17204a96](https://github.com/aphelion105/northlight/commit/17204a969342d2e146fef70d9865f64319dcf83e) |
| [C] | **Merge** · Merged 17204a96 into dalaran crowd128 (registered x64 client builds 8e5963e3 and 01d6d177). | [360c528a](https://github.com/aphelion105/northlight/commit/360c528a48097303401aee016194b718a1a1e1d7) |
| [C] | Used owner-thread draw checks and early shadow work on linked D3D9Ex. | [5f849a4a](https://github.com/aphelion105/northlight/commit/5f849a4aababb1f081373ef254f6a015606325ab) |
| [C] | Kept Vulkan crowd shadows resident and shared conservative point-shadow face selection. | [3616c765](https://github.com/aphelion105/northlight/commit/3616c765b0a7d82616f69cbf9e7fa42bb208707f) |
| [C] | Documented shared crowd rules, depth packing and private desktop validation. | [6d861fd2](https://github.com/aphelion105/northlight/commit/6d861fd2ee34d4e745ff15431c430c05a661f854) |
| [C] | Checked the audited DXVK 3.2 pacing path and rejected other version strings. | [cca49bb6](https://github.com/aphelion105/northlight/commit/cca49bb6ddca4697af16cf24d27abaae9a7e5395) |
| [C] | Shared conservative cube culling with D3D11 and linked Vulkan and retained resident sun casters. | [fd0f2e9e](https://github.com/aphelion105/northlight/commit/fd0f2e9e0b3d611a8772b3d3e3e4a133ee665ad4) |
| [F] | Prevented stale point-shadow faces across DXVK 3.2 cache restores. | [c25688e5](https://github.com/aphelion105/northlight/commit/c25688e5b2a4fe242a12aeb767b6600583ebd1a9) |
| [C] | Verified replay state restoration across both directional submission paths. | [1de7db9f](https://github.com/aphelion105/northlight/commit/1de7db9fbbc64c4fa425f570e38c714385d01bb4) |
| [C] | **Merge** · PR #87 to share crowd rendering and shadow culling across D3D9, D3D11 and Vulkan. | [c323c68e](https://github.com/aphelion105/northlight/commit/c323c68e0de9d7a73d9229199da7f6243a020418) |
| [C] | Refreshed 0.4.1 for crowded cities, persistent sign shadows and DXVK 3.2. | [2c00a52b](https://github.com/aphelion105/northlight/commit/2c00a52b0c71bb295821589e657a7dc2eef824ba) |

### 2026-12-16

16 commits, including 3 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [A] | Added Vulkan support for WowClient64 v0.9.0-dda4e629. | [313d774c](https://github.com/aphelion105/northlight/commit/313d774c0e8611566c78e5290b9983c40a672280) |
| [C] | Moved detailed guidance from AGENTS.md to the .agents directory. | [6b446540](https://github.com/aphelion105/northlight/commit/6b4465400ae5bb95c3e13be62e45087cb603bdb6) |
| [A] | Added menu backdrop detection, geometry and weather handling to the Vulkan layer. | [1c1184b1](https://github.com/aphelion105/northlight/commit/1c1184b13481004af0730f6c14bca39b90688fd5) |
| [F] | Fixed D3D11 build failure relating to ReShade. | [a6c79b63](https://github.com/aphelion105/northlight/commit/a6c79b63ab3804e8278bbe81ea4a4d71f25c1b1f) |
| [A] | Enabled screen weather in the Vulkan layer and documented the remaining comparison limits. | [5c81c8fe](https://github.com/aphelion105/northlight/commit/5c81c8fe4666d8154375b8f628459a5246105d80) |
| [A] | Added a sky rendering plan and updated the Vulkan layer guide. | [13d03059](https://github.com/aphelion105/northlight/commit/13d030599b1771c7ac96123e07077be65d10460d) |
| [C] | Wired Sky celestial profile keys, live reloads and per-frame SkyFrame. | [6e40cd41](https://github.com/aphelion105/northlight/commit/6e40cd41558273937abf26d01cdbaa9c76acc3f7) |
| [F] | Skipped the Windows-only gameplay benchmark entry point test on other CI platforms. | [65467311](https://github.com/aphelion105/northlight/commit/65467311b7d15894aa000f9cf233f48a420d28f1) |
| [C] | Ran Vulkan Regional Appearance LUT grading on every world frame. | [0e3e27b1](https://github.com/aphelion105/northlight/commit/0e3e27b1732f12d16fa0ddb71b342fd927cee555) |
| [C] | Preserved native foreground effects over water and faded fogged reflections across backends. | [124a4a0b](https://github.com/aphelion105/northlight/commit/124a4a0b3884d5cd5543054e7a33a5a98ea7f625) |
| [C] | **Merge** · Merged 0e3e27b1 into water foreground fog (run Vulkan Regional Appearance LUT grading on every world frame). | [5b3f798a](https://github.com/aphelion105/northlight/commit/5b3f798a880c353189d76e45b90c13b86bf09ec3) |
| [C] | Shared water reflection tracing, fog ranges and foreground blend rules across renderers. | [00526216](https://github.com/aphelion105/northlight/commit/00526216ed61adc36994974a5cb868b47ca0172b) |
| [C] | Drove Vulkan Horizon Haze, NightBrightness and twilight fill from SkyFrame. | [4583cedc](https://github.com/aphelion105/northlight/commit/4583cedc4f2560179ea552b26516a4581e0f12ee) |
| [C] | Defined stencil states used by the water mask mirror fixture. | [6e531256](https://github.com/aphelion105/northlight/commit/6e531256aed0eb8a5a0d0076547963258339a795) |
| [C] | **Merge** · Merged 4583cedc into water foreground fog (drive Vulkan Horizon Haze, NightBrightness and twilight fill from SkyFrame). | [0afcb981](https://github.com/aphelion105/northlight/commit/0afcb9815ed5950b413b22a70f9c2cdf8ab38c29) |
| [C] | **Merge** · PR #88 to preserve foreground effects over water and fade fogged reflections across renderers. | [22329db4](https://github.com/aphelion105/northlight/commit/22329db4fe17fb3e9d0e61af304e643f2f3dfbba) |

### 2026-12-17

35 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Updated 0.4.1 release notes and changelog for water and reflection fixes. | [31036e4d](https://github.com/aphelion105/northlight/commit/31036e4d8fda905e9f75b3f678f7ca6b760a78c9) |
| [C] | Documented how to run an individual test. | [125b04b4](https://github.com/aphelion105/northlight/commit/125b04b4ad276895f95d01427f7bcf073ae23be8) |
| [C] | Wired 2D cloud shadows into Vulkan WorldLighting while keeping 3D sky clouds. | [312cb6df](https://github.com/aphelion105/northlight/commit/312cb6dfbd05ff4dd42e537666ade05c4551bcd6) |
| [C] | Compiled Vulkan shaders in parallel to reduce GPU test startup time. | [d5f645a2](https://github.com/aphelion105/northlight/commit/d5f645a23b2fa6726d88c8fe6dafd4cc9fcbd3ac) |
| [C] | Reviewed Vulkan layer compliance and corrected the implementation guide. | [2e262f65](https://github.com/aphelion105/northlight/commit/2e262f65b106047acb05c8e8717cc98e03721b2a) |
| [A] | Added dual-source sun and moon directional shadows to Vulkan WorldLighting. | [0c1b079c](https://github.com/aphelion105/northlight/commit/0c1b079c1410c34c849c81e0f21c21076876d32d) |
| [C] | Updated live client testing and x64 build identification instructions. | [fa4066de](https://github.com/aphelion105/northlight/commit/fa4066de1ad788dab3a1f1371c85de81abd7d655) |
| [C] | Intercepted sky-band draws for Forever sky dome and skyLayers capture. | [360946f9](https://github.com/aphelion105/northlight/commit/360946f991c4ba269b6df9331e68c9d6a7fa91d4) |
| [A] | Added textured sun and moon discs, glare, cloud occlusion and solar veil to the Vulkan layer. | [2cb12502](https://github.com/aphelion105/northlight/commit/2cb12502494c05a38c94a7a48e5f7d16bec831f5) |
| [C] | Captured sky lightning flashes into Vulkan LocalFlash via shared lobe helper. | [c72e3500](https://github.com/aphelion105/northlight/commit/c72e35007b224504e0f9361e4d0eef95e5677b8e) |
| [F] | Corrected Vulkan sky flash sampling, host readback, fence access and slot reuse. | [3eaa4c8d](https://github.com/aphelion105/northlight/commit/3eaa4c8dde71472b08a6e93632d77f7cdd9ffbb2) |
| [C] | Qualified both emissionRow(...) calls as NorthlightCelestialGlow::emissionRow(...) in celestial_veil.inl. | [4937226d](https://github.com/aphelion105/northlight/commit/4937226d134b8d2b89193fbf9cba240be03267ea) |
| [C] | Captured 6-face Aurora radiance and wired Sky lighting into Vulkan Probe GI. | [e02a9924](https://github.com/aphelion105/northlight/commit/e02a9924304bff8b5653d5900af94f9a916b1c7f) |
| [F] | Stabilized moving local lights and applied native distance fog to water across renderers. | [e78e3df9](https://github.com/aphelion105/northlight/commit/e78e3df987b38bba14285bdff8e281dd5f98856a) |
| [F] | Prevented concurrent aurora descriptor changes and stale lighting after map or time changes. | [973b9964](https://github.com/aphelion105/northlight/commit/973b9964032743e2c562eea54a5b878eac1fa36a) |
| [R] | Removed the obsolete Vulkan shadow self-review document. | [88cb2754](https://github.com/aphelion105/northlight/commit/88cb275475cf7131cd3a73750b251c329e64354a) |
| [C] | **Merge** · PR #89 to stabilize moving local lights and restore distance fog on water. | [3bc6f53e](https://github.com/aphelion105/northlight/commit/3bc6f53ee56721d331db4cf361dad298e1a2aa56) |
| [C] | Occluded solar glare and veil using shared disc visibility across renderers. | [aadd6c65](https://github.com/aphelion105/northlight/commit/aadd6c65753c931f10a9c4e6aa43e71a1800fa01) |
| [C] | **Merge** · PR #90 to stop solar glare and veil leaking through trees and indoor geometry. | [6068d5b8](https://github.com/aphelion105/northlight/commit/6068d5b823e4541c862dea93d28d3d8674bf8188) |
| [C] | Refreshed 0.4.1 for solar glare, moving lights, water fog and Vulkan skies. | [50cb8c5a](https://github.com/aphelion105/northlight/commit/50cb8c5acb9e1c08115353b7606cc50c7cd18546) |
| [C] | Qualified native D3D9 without RESZ at 1x and restored particle lights. | [ae4b4942](https://github.com/aphelion105/northlight/commit/ae4b4942f63c5191a56ed6a1b29069354e2e99b0) |
| [C] | Applied the Windows HDR colour workaround to bundled DXVK 2.7.1. | [63f35e0c](https://github.com/aphelion105/northlight/commit/63f35e0cf6f3402aaea74547dfdf96e0ff90f5de) |
| [C] | Staged Sky assets in gameplay benchmark and complete Vulkan Sky test suite. | [cb84482f](https://github.com/aphelion105/northlight/commit/cb84482fe67b36b383ec222569cce64cc8dba308) |
| [C] | Refreshed 0.4.1 notes for DXVK 2.7.1 HDR and native D3D9 lighting. | [2d31d42d](https://github.com/aphelion105/northlight/commit/2d31d42d1c6344c9233fd272a0ab429736151ff9) |
| [F] | Made Forever celestial rendering respect the Sky gate and corrected the verification record. | [d0d919de](https://github.com/aphelion105/northlight/commit/d0d919de6bf7d8f0bc07174b0749311128623f4b) |
| [F] | Corrected GPU tests to select the system D3D9 library and distinguish native runs from DXVK. | [cbe11090](https://github.com/aphelion105/northlight/commit/cbe11090ad8231dd738d6dc0cd8e4c01a528e145) |
| [F] | Made aurora capture opt-in to avoid a CPU dump stall during the benchmark window. | [15780aad](https://github.com/aphelion105/northlight/commit/15780aad1456c96a3f3a24e33ab114b3279c265f) |
| [C] | Recorded sky comparisons at 2560×1440 between x64 DXVK and the Vulkan layer. | [0f3bc1d4](https://github.com/aphelion105/northlight/commit/0f3bc1d4b6207530333961f9007ce4ced89513b2) |
| [C] | Culled hidden camera work and stabilized local light and shadow rendering. | [06614ab3](https://github.com/aphelion105/northlight/commit/06614ab3940a3d14a7af739b134bf3897ac3f44d) |
| [C] | **Merge** · PR #91 to cull hidden camera work and stabilize local lighting and lamp shadows. | [ed5c71fd](https://github.com/aphelion105/northlight/commit/ed5c71fd313233797f41517f098280150b5c2239) |
| [C] | Rebuilt all Northlight caches on the December 18 upgrade to 0.4.1. | [1c67f78d](https://github.com/aphelion105/northlight/commit/1c67f78dfcc704f9fb7754fd4f8da0850e76833b) |
| [C] | Documented the 0.4.1 cache refresh, local lighting and seven verified downloads. | [ee9aa4bd](https://github.com/aphelion105/northlight/commit/ee9aa4bdeb205b2124fef1f5be22f69c924a38cd) |
| [C] | **Merge** · PR #92 to refresh 0.4.1 and rebuild all Northlight caches on upgrade. | [1f20ff75](https://github.com/aphelion105/northlight/commit/1f20ff756a1f6f8861da0d757439d0f4098bf07e) |
| [C] | Accepted Vulkan layer Sky family and recorded D3D9 parity receipts. | [d2198b31](https://github.com/aphelion105/northlight/commit/d2198b312ae134ef84063677cce78fb4c4cc411b) |
| [C] | Rebuilt shared and backend caches during D3D11 and native Vulkan installation. | [3bd3ed1f](https://github.com/aphelion105/northlight/commit/3bd3ed1f88e39dec1a46ed1409bef1fd111d230b) |

### 2026-12-18

29 commits, including 10 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Documented automatic D3D11 and native Vulkan cache rebuilds in 0.4.1. | [1808df55](https://github.com/aphelion105/northlight/commit/1808df553e725963d6460a03e5d2d21cfd29abd1) |
| [C] | **Merge** · PR #93 to refresh all Northlight caches during D3D11 and native Vulkan updates. | [78fa3ca3](https://github.com/aphelion105/northlight/commit/78fa3ca34b37b2b12f19faaaab10d52048bade3d) |
| [C] | Kept D3D9 water tiles out of foreground restoration so waves and fog survive. | [0a8fea9c](https://github.com/aphelion105/northlight/commit/0a8fea9cd24d5ea368a5e218c1407937976ad2a4) |
| [C] | Documented continuous water and the verified 0.4.1 packages. | [7df6b971](https://github.com/aphelion105/northlight/commit/7df6b97164d90f9f1c34d3b1619ac47f23f4693b) |
| [C] | **Merge** · PR #94 to keep waves and fog across D3D9 water tiles and refresh 0.4.1. | [67d99875](https://github.com/aphelion105/northlight/commit/67d9987578a808aa1acb333dd1e610059b8042ae) |
| [F] | Hid the stock moon each frame to prevent a second moon appearing with Forever sky on Vulkan. | [1707fd02](https://github.com/aphelion105/northlight/commit/1707fd02dcb6581b07c1df56ada12f1d9cedd88d) |
| [C] | Kept Dalaran lamp and moon shadows from dropping out in the Vulkan layer. | [cfce42f7](https://github.com/aphelion105/northlight/commit/cfce42f7a4a4567b3c3270f6852ac95ce9c9be8a) |
| [C] | Shared clear-sky fog coverage and baked lighting across D3D9, D3D11 and Vulkan. | [8a10a1a9](https://github.com/aphelion105/northlight/commit/8a10a1a97bed3f9996e307ec227d5dce339867fe) |
| [C] | **Merge** · PR #95 to restore clear skies and smooth baked lighting across renderers. | [dcac9129](https://github.com/aphelion105/northlight/commit/dcac9129e552c98999fb5f8aaf7114d9a8601647) |
| [C] | Updated the 0.4.1 changelog and downloads through the clear-sky and shadow fixes. | [c57405e7](https://github.com/aphelion105/northlight/commit/c57405e782e6bc9adaee73c6273931d10c33c1ad) |
| [C] | **Merge** · PR #96 to update 0.4.1 release notes and changelog through #95. | [98ee5b3b](https://github.com/aphelion105/northlight/commit/98ee5b3b4fa2e328576f0c91ff28bc4cb60083bb) |
| [F] | Stabilized lamp shadows across renderers and kept the last 15 seconds of x86 QA replay. | [88636933](https://github.com/aphelion105/northlight/commit/88636933d7bb9aa88ecf65f3552a321e9695497f) |
| [C] | Asserted the cube projection scale in the D3D9 face-pass device test. | [c4bb8ff7](https://github.com/aphelion105/northlight/commit/c4bb8ff77ae22eb217024136bc1467fcf1122075) |
| [C] | **Merge** · PR #97 to stabilize lamp shadows across backends and keep a rolling 15-second QA trace. | [ba0b39fa](https://github.com/aphelion105/northlight/commit/ba0b39faa7921725df4ce29a0ad713fd3d25f007) |
| [F] | Ran Vulkan world effects once per frame and excluded skybox draws from masks. | [95b45033](https://github.com/aphelion105/northlight/commit/95b45033d639e6e463a226440f79939ac07cb8ee) |
| [C] | Refreshed 0.4.1 release notes for steady lamp lighting, rolling QA and Vulkan effects. | [264bb47c](https://github.com/aphelion105/northlight/commit/264bb47c5a07cbc939d8156c462208092de17e5d) |
| [C] | Tracked the QA recorder as an unavailable Vulkan setting in the shared key table. | [6510d9b0](https://github.com/aphelion105/northlight/commit/6510d9b030ae2a05d5534aec5efdb7a62f2fc3e7) |
| [C] | **Merge** · PR #98 to refresh 0.4.1 release notes for Stormwind lighting, rolling QA and Vulkan effects. | [a65c2eb9](https://github.com/aphelion105/northlight/commit/a65c2eb900f2e4fc8c04e95f98d36e24ef1dc13d) |
| [C] | Shared point shadow filtering and reuse across renderers. | [0153b1bd](https://github.com/aphelion105/northlight/commit/0153b1bda987167da528d203604cc2dd5b993d80) |
| [C] | Adapted the archived seam test to the shared texel size parameter. | [e836e113](https://github.com/aphelion105/northlight/commit/e836e1131c0d80c83332fe18bf61e9b38788a69f) |
| [C] | **Merge** · PR #99 to share point-shadow filtering and reuse across renderers. | [bfdcb2b7](https://github.com/aphelion105/northlight/commit/bfdcb2b7b7c2b01d65b6ca736da69c2d6256afae) |
| [C] | Shaded Vulkan layer depth effects with the camera the client drew with. | [2aa6d65a](https://github.com/aphelion105/northlight/commit/2aa6d65a1a61a56617103ced56c84f09ba335f9b) |
| [C] | Shared shadow preparation and reused composite distances across renderers. | [561a8828](https://github.com/aphelion105/northlight/commit/561a88282540acfeac6c1799e63b96eb475a6f98) |
| [C] | **Merge** · PR #100 to share shadow preparation and distance-grid compositing across renderers. | [e944a985](https://github.com/aphelion105/northlight/commit/e944a985c50ad7dfc769700bc6aba80610934300) |
| [C] | Shared point-shadow filter taps and paired cube clipping planes. | [af77e3af](https://github.com/aphelion105/northlight/commit/af77e3af653197ccc5280ae198e4d7a44f879703) |
| [C] | **Merge** · PR #101 to optimize shared point-shadow clipping and filtering across renderers. | [d9d508a4](https://github.com/aphelion105/northlight/commit/d9d508a4e3f46be10854c5c370c11ce17e1e6b0b) |
| [C] | Limited PCSS blocker searches and simplified point shadow clipping. | [6b8b98d0](https://github.com/aphelion105/northlight/commit/6b8b98d0e7cf0669deaa2c988816103c058bf072) |
| [C] | Preserved the early facing test and exact glint output in shared PCSS. | [d6042e03](https://github.com/aphelion105/northlight/commit/d6042e031cf5613b24480f4b7b3033aabb475438) |
| [C] | **Merge** · PR #102 to reduce shared point-shadow clip setup and stop saturated PCSS searches. | [399a7763](https://github.com/aphelion105/northlight/commit/399a7763796e6b3e83c8a0e7dfcdffaeb2824aae) |

### 2026-12-19

42 commits, including 10 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Skipped unrelated lamp palette updates and accelerated shared cube projections and tag probes. | [38052208](https://github.com/aphelion105/northlight/commit/38052208377f49df65e9343625723eead13acb45) |
| [C] | **Merge** · PR #103 to reduce shared point-shadow projection and lamp cache costs. | [58d6bf1b](https://github.com/aphelion105/northlight/commit/58d6bf1b8e7f9cbdc519d72a266df54c1b28e901) |
| [C] | Reused completed point-shadow faces with exact single-bone poses and simplified shared bounds checks. | [cebb2a37](https://github.com/aphelion105/northlight/commit/cebb2a37c924ca6437f0cd7e600b1b6895690ab9) |
| [C] | Kept early sphere rejection for direct cube queries. | [4f6e75bb](https://github.com/aphelion105/northlight/commit/4f6e75bb298a785af33b490cf986f5a849fdbd08) |
| [C] | **Merge** · PR #104 to reuse completed point-shadow faces and simplify shared caster bounds. | [bf22931b](https://github.com/aphelion105/northlight/commit/bf22931bc4d7b7145c00386f26ff8ee4938459d9) |
| [C] | Refreshed 0.4.1 for faster local shadows and the Vulkan camera fix. | [39da75db](https://github.com/aphelion105/northlight/commit/39da75db993d87b9370bbd7b8f5226c37b85fd5e) |
| [C] | Culled empty local light projections before merging direct and fog bounds. | [0e335af2](https://github.com/aphelion105/northlight/commit/0e335af25bb8bdf3d8b887b134098356d98b32ce) |
| [C] | **Merge** · PR #106 to cull offscreen lights before batching and limit fog draws to contributing lamps. | [b35d70a8](https://github.com/aphelion105/northlight/commit/b35d70a84f2542a7725e6e50e29ffa474453a772) |
| [C] | Simplified PCSS blocker distances and shared bilinear point shadow weights. | [61175420](https://github.com/aphelion105/northlight/commit/61175420884227acdff48c8ce1df39b0bd6468d1) |
| [C] | **Merge** · PR #107 to reduce per-sample work in shared point shadow filters. | [9cfa09ad](https://github.com/aphelion105/northlight/commit/9cfa09add1ba126f0296f548825983982b9a40c8) |
| [C] | Shared half-resolution room filter taps and read exact scene and fog texels. | [f942c2ad](https://github.com/aphelion105/northlight/commit/f942c2adb9c92a820dfd2f67e7c0b9388375c3b4) |
| [C] | **Merge** · PR #108 to reduce WorldCompositeRooms filtering cost with shared four-tap shader helpers. | [862a4915](https://github.com/aphelion105/northlight/commit/862a4915f175e54068a747384487d10052abab91) |
| [C] | Shared point shadow tap traversal and skipped zero-weight light corrections. | [a985cb69](https://github.com/aphelion105/northlight/commit/a985cb6916e78db4ac2a987a3e381bfff6753915) |
| [C] | **Merge** · PR #109 to reduce PointLight receiver work and share shadow tap traversal. | [ce8b731f](https://github.com/aphelion105/northlight/commit/ce8b731f09a35bfaeebde1142809493c1ee48096) |
| [C] | Grouped shared SSAO depth reads by angle and skipped off-screen taps. | [b4dfe879](https://github.com/aphelion105/northlight/commit/b4dfe879f9ee0a211058ba599a3ba09d51be266a) |
| [C] | **Merge** · PR #110 to improve shared SSAO depth locality and reject off-screen samples before fetching. | [9b649660](https://github.com/aphelion105/northlight/commit/9b649660a13e17b2e15f8085b72ce5f2f711a059) |
| [C] | Skipped redundant depth work in shared HDAO, HBAO+, GTAO and ASSAO kernels. | [1cdbf724](https://github.com/aphelion105/northlight/commit/1cdbf724d8a863cb3ede53dff8bbd9a832136dc6) |
| [C] | Initialized rejected AO samples and simplified SM5 branches. | [3d913ca3](https://github.com/aphelion105/northlight/commit/3d913ca3d27570b487a122adcdedc0ca9d48b803) |
| [C] | **Merge** · PR #111 to reduce depth reads in shared HDAO, HBAO+, GTAO and ASSAO shaders. | [a04df2b6](https://github.com/aphelion105/northlight/commit/a04df2b6e3bfd4465e8ee5f73f8b301459d9f5b5) |
| [C] | Skipped redundant directional shadow work and shared PCSS row sampling. | [a798924e](https://github.com/aphelion105/northlight/commit/a798924ed3d14628b6bec56e19db0148b82faa03) |
| [C] | **Merge** · PR #112 to reduce ShadowFilter cost with shared directional PCSS helpers. | [cb7b2f45](https://github.com/aphelion105/northlight/commit/cb7b2f457397c69b4ff5e359ad7fb4e033a14bba) |
| [C] | Shared point shadow texel bounds and skipped empty PCSS blend writes. | [dc62502d](https://github.com/aphelion105/northlight/commit/dc62502da5e55252fb44fe02a636e032ef9cf98f) |
| [C] | **Merge** · PR #113 to streamline point shadow texel addressing and skip zero PCSS blend writes. | [01524b55](https://github.com/aphelion105/northlight/commit/01524b55d4cf34832e9b93bec003c24965d41fb2) |
| [C] | Refreshed 0.4.1 for faster ambient occlusion, lighting and shadows. | [6bdb5e0c](https://github.com/aphelion105/northlight/commit/6bdb5e0cb64f9719586a73ddc944e3f283a3ee49) |
| [C] | Shared lamp ownership and capture safeguards across renderers. | [5cb9d929](https://github.com/aphelion105/northlight/commit/5cb9d929b64a3b1da852114695894fa3a3abdb96) |
| [A] | Added Vulkan fog plan with 4 rounds of self-review to harden. | [763c023c](https://github.com/aphelion105/northlight/commit/763c023c4e1d1c1b73bb4d3f323c1a5c1c9b1a08) |
| [A] | Added the Vulkan fog settings gate and recorded the baseline for D3D9 comparisons. | [7fce4988](https://github.com/aphelion105/northlight/commit/7fce49888310030279f741a438eec4885f367f0d) |
| [C] | Shared the D3D9 imported fog bank through NorthlightImportedFog. | [bf9e0b81](https://github.com/aphelion105/northlight/commit/bf9e0b8154381941ec6a6b9e904fb972a0f187cd) |
| [C] | Drove layer fog from the profile medium under fogParity. | [061430c6](https://github.com/aphelion105/northlight/commit/061430c6e75e954eca5fa660132343a483d0bf6f) |
| [C] | Shadowed moon, regional and fog cloud shafts under fogParity. | [9de00b77](https://github.com/aphelion105/northlight/commit/9de00b77b46cedbf02b2ff424a731f749baf7bd4) |
| [C] | Matched D3D9 horizon haze under imported fog. | [eed32216](https://github.com/aphelion105/northlight/commit/eed322167c9ccffed64099b6386301c2ac73b31c) |
| [C] | Drew lamp fog for every selected lamp up to LocalLightLimit. | [b807cdc0](https://github.com/aphelion105/northlight/commit/b807cdc014ec5e799b69cb87b748d347735e6e11) |
| [A] | Added compute dispatch and a froxel fog atlas with history to the layer. | [9bf6ecfd](https://github.com/aphelion105/northlight/commit/9bf6ecfd8f83af7a1decf55acf387890e90e8f1e) |
| [C] | Accumulated regional and raymarched fog with D3D9 FogTemporal. | [89222df1](https://github.com/aphelion105/northlight/commit/89222df135eb935cdffbc217fcb0beee84eab178) |
| [A] | Added a SPIR-V rewriter that folds spell fog into translucent shaders. | [b4a94bcb](https://github.com/aphelion105/northlight/commit/b4a94bcb7b1cbd2b46a5918339aa92148426f06b) |
| [C] | Folded spell fog for all SpellLayerClasses through the SPIR-V rewriter. | [ac5d2b51](https://github.com/aphelion105/northlight/commit/ac5d2b514fc76af768aa819d09ab46565b469c4e) |
| [F] | Added the missing light attachment type to the model replay pool test. | [243f917c](https://github.com/aphelion105/northlight/commit/243f917cd2e81e44b60c31f18dadf8c2c837c2cb) |
| [F] | Isolated draw admission tests from crowd probing and camera depth classification. | [80ddf06d](https://github.com/aphelion105/northlight/commit/80ddf06d85310e81d63d3a74ec7ed4fa51eaad91) |
| [C] | Used the regional fog curve for spell fog without an imported profile. | [929e9c87](https://github.com/aphelion105/northlight/commit/929e9c87de38ca9434b2877de578c97d3b07748e) |
| [A] | Enabled fog in the Vulkan layer, added GPU tests and updated benchmark detection. | [50367652](https://github.com/aphelion105/northlight/commit/503676527d3494a28e2d54ecee07a2b847c0a8c7) |
| [F] | Corrected how lantern light combines with fog and horizon haze. | [5bdcb737](https://github.com/aphelion105/northlight/commit/5bdcb7373428bad97f7afe2912c97fa02141b87a) |
| [C] | Updated the x64 client offsets for build v0.9.1-fd0cb299. | [07a4d36d](https://github.com/aphelion105/northlight/commit/07a4d36d4eb5fa43b9e737bd03ae5da72f22ce22) |

### 2026-12-20

14 commits, including 3 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Shared CPU kernels, accelerated optional x86 model processing and verified scene recovery. | [a6cc38be](https://github.com/aphelion105/northlight/commit/a6cc38be1364e495c42ddf182598e7497bdaf711) |
| [C] | **Merge** · Integrated current main with Vulkan fog and updated x64 client support. | [62268b25](https://github.com/aphelion105/northlight/commit/62268b250ac16aa47e1ded8486bf763648c15568) |
| [C] | Checked shared atmospheric density in both Vulkan fog passes. | [b43384ce](https://github.com/aphelion105/northlight/commit/b43384ce905dee46f9433e6070a2a928063e8b30) |
| [C] | **Merge** · PR #114 to share CPU and shadow optimizations, add optional x86 acceleration and check scene recovery. | [fe700570](https://github.com/aphelion105/northlight/commit/fe700570e65ccff3b15b57711c5af915a79aa296) |
| [C] | Documented 0.4.1 source updates and measured performance across eight rendering paths. | [0b3545f5](https://github.com/aphelion105/northlight/commit/0b3545f5545cd6e9458c00674cee54b790ff96cb) |
| [C] | Refreshed Northlight 0.4.1 with verified client optimizations and Vulkan fog updates. | [034665c1](https://github.com/aphelion105/northlight/commit/034665c152e925a4b1ebf0068b16361e2c4e44fa) |
| [F] | Fixed black cobwebs by protecting transparency in the world composite and applying fog to spell effects. | [657a9439](https://github.com/aphelion105/northlight/commit/657a94399e52020e2399257de27beb00b42d01e8) |
| [C] | **Merge** · PR #116 to fix black cobwebs: protect alpha effects in the world composite and fog the spell fold. | [d95c475d](https://github.com/aphelion105/northlight/commit/d95c475dad2573342c371416734071df1b0bd3b4) |
| [F] | Used world depth to fog stock water when no Tideglass surface was confirmed. | [51c778ec](https://github.com/aphelion105/northlight/commit/51c778ec894b9ea3363ec616160cc9dd1af8a050) |
| [C] | Read frame, weather and sky proofs from the client builds catalog. | [052d53cf](https://github.com/aphelion105/northlight/commit/052d53cfc76d87c4de1ce904c682c3a4a6b138f7) |
| [C] | Renamed Vulkan output files to ensure naming consistency, old files are ignored. | [79a96b99](https://github.com/aphelion105/northlight/commit/79a96b99cfe8b028458139e125460e163e807919) |
| [C] | Explained why spell fog can log an unavailable terrain field just after a teleport. | [b1db2010](https://github.com/aphelion105/northlight/commit/b1db20105024196017ca0bb1e23c50341ca7074f) |
| [C] | Cut per-call cost in the Vulkan layer and added profiling tools. | [d94fa490](https://github.com/aphelion105/northlight/commit/d94fa490691511affd4f52ccb4346f4446087d92) |
| [A] | Added frame pacing logs to the Vulkan layer, packed probe GI on a worker. | [5b16b33d](https://github.com/aphelion105/northlight/commit/5b16b33db53bb2d86ca488c0f6a9bbe400cac713) |

### 2026-12-21

18 commits · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Accelerated crowded scenes on x86 DXVK and protected 4K readbacks. | [a875ee08](https://github.com/aphelion105/northlight/commit/a875ee08fd5edf077ad574ef319078c5b9823a11) |
| [A] | Added Vulkan effect timings to the Performance page. | [82ef107a](https://github.com/aphelion105/northlight/commit/82ef107a68d69ccfa20a44b2ee457442b49ec938) |
| [F] | Corrected torch glow and the way fog covers cobwebs in the Vulkan layer. | [7eb61728](https://github.com/aphelion105/northlight/commit/7eb61728d658dcfb22fdb8cd92d6c3d8ae9fc70b) |
| [F] | Corrected the Vulkan fog test scene and GPU checks for shadow coverage. | [d6536bd2](https://github.com/aphelion105/northlight/commit/d6536bd27732de49e651002ed5c41c76e8d75e14) |
| [F] | Restored canopy and crown lighting and sharpened character contact shadows. | [c5637f3b](https://github.com/aphelion105/northlight/commit/c5637f3ba56eb638e1bd4667dd78909b9c129917) |
| [A] | Registered x64 client build 0ddf1f58 for shadow control. | [7b615b34](https://github.com/aphelion105/northlight/commit/7b615b347a82d5672a2c562272a2654de247aad4) |
| [F] | Stabilized timing values on the Performance page and added a peak time column. | [6de6d478](https://github.com/aphelion105/northlight/commit/6de6d4787ecc164e0a58e3587abc1094a0e9ccfd) |
| [C] | Clarified Vulkan GPU timings on the Performance page. | [e5b145de](https://github.com/aphelion105/northlight/commit/e5b145def9ecb6a9e7bbe4cc87fe451cd89ecbc2) |
| [C] | Grouped settings by task and added guidance for first launch. | [ca5251c9](https://github.com/aphelion105/northlight/commit/ca5251c9365327af93e401d319abef6aa642495b) |
| [C] | Documented the Northlight 0.4.1 package rebuild and upgrade path. | [58d64aa1](https://github.com/aphelion105/northlight/commit/58d64aa1db01f1238dacc4ae1c9f21950d2ec68e) |
| [C] | Logged which manifest entry Northlight loads and how many proofs pass in each group adjust how frame serial getter are handled. | [560b2eac](https://github.com/aphelion105/northlight/commit/560b2eacf23c8caecdfc4f3aa5312eebb9869316) |
| [F] | Restored Northlight effects on clients using Vulkan extended dynamic state. | [f2b4701f](https://github.com/aphelion105/northlight/commit/f2b4701f42dad75f66604cd5383fb133ebaa07f1) |
| [C] | Revised the Vulkan plan to retain game pipelines and use fixed depth state for effect copies. | [7e917b37](https://github.com/aphelion105/northlight/commit/7e917b372e9a14d53116a48568e5f4dbc6d84c4e) |
| [C] | Made rain flow and fade on the lens across Northlight renderers. | [090f6d51](https://github.com/aphelion105/northlight/commit/090f6d513a54848b029c8743bda80ab0931ad5da) |
| [C] | Documented the Northlight 0.4.1 weather and Vulkan update. | [dddb6bfa](https://github.com/aphelion105/northlight/commit/dddb6bfacf3e9cbb8090f78c0426c0a6c1ba330e) |
| [C] | Expanded guidance on screenshots, runtime logs and test execution. | [657a6d5f](https://github.com/aphelion105/northlight/commit/657a6d5f1ca73313d76ff3344f33c5b1a7ca3011) |
| [C] | Documented test discovery and targeted runs before running a full suite. | [66ad3821](https://github.com/aphelion105/northlight/commit/66ad382119bfb306ef655243cabb8b402806f8ed) |
| [C] | Scaled graphics presets, stabilized terrain lighting and kept GI and shadows available under pressure. | [67a2c5a4](https://github.com/aphelion105/northlight/commit/67a2c5a4d8dbeefe2b204952b287171c4a4d0060) |

### 2026-12-22

20 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Refactored Vulkan layer to utilise `VK_EXT_extended_dynamic_state`. | [34bd32fa](https://github.com/aphelion105/northlight/commit/34bd32fa111046744b16a36672b22159d30ea4a3) |
| [C] | Split architecture document into sub files for easier agent reading. | [73ba7c89](https://github.com/aphelion105/northlight/commit/73ba7c89d5582682982b27a1e8f66a69f534944e) |
| [F] | Restored Vulkan effects in scenes with few visible objects, including parts of Stormwind. | [f2009c52](https://github.com/aphelion105/northlight/commit/f2009c522a12a49ef4c7a9b609258a864c04906e) |
| [C] | Adjusted run_tests `HEARTBEAT_SECONDS` value to be 60 instead of 30. | [5e6972f2](https://github.com/aphelion105/northlight/commit/5e6972f27b477bc622caf01deed698149857c764) |
| [C] | Updated run_tests.py to show the current test number being run and the total tests being run next to each completed test name. | [56e79673](https://github.com/aphelion105/northlight/commit/56e79673d881146260f986bf4af828a12fa68ddd) |
| [C] | Updated test to account for change to run_test.py. | [2a2b9288](https://github.com/aphelion105/northlight/commit/2a2b9288c48a3edfd949f43723b50f5d3a80b7c8) |
| [C] | Extracted Vulkan parity keys into own document. | [31253539](https://github.com/aphelion105/northlight/commit/312535394f73c378d7420ddc7eb0d596026592dd) |
| [C] | Moved screen weather into own document. | [a9ebe80f](https://github.com/aphelion105/northlight/commit/a9ebe80f9ad2bb6319e724360c6271b9d83c2a35) |
| [F] | Stopped world shadows flickering when turning by using the current camera for buildings and models. | [0bceb502](https://github.com/aphelion105/northlight/commit/0bceb502c42604ac3760ee645ff89971842450bf) |
| [C] | Moved more architecture documentation into their own files. | [f06ab72d](https://github.com/aphelion105/northlight/commit/f06ab72d4a10f2dac18f6782260340c7afd6904e) |
| [F] | Stopped lamp shadows flickering when multiple lights competed for one free slot. | [fc53567b](https://github.com/aphelion105/northlight/commit/fc53567b3ac573bbd4420843c4cc586127e40782) |
| [C] | Located x64 D3D9 client state by signature and refreshed renderer regression tests. | [6c40bf3c](https://github.com/aphelion105/northlight/commit/6c40bf3c7286e43fa7a4d026d4cf56702cda34c5) |
| [F] | Preserved ghost transparency over Tideglass water and lit models. | [28561726](https://github.com/aphelion105/northlight/commit/28561726d73ffb9cb50f10f6fc8edbb43aca8b87) |
| [F] | Fixed source-linked D3D9Ex creation, scene replay and shutdown. | [c18da57b](https://github.com/aphelion105/northlight/commit/c18da57b6cd2ccbe910053013e30974bbe7a0852) |
| [C] | **Merge** · PR #126 to preserve ghost transparency near water and fix source-linked D3D9Ex replay. | [57576fb1](https://github.com/aphelion105/northlight/commit/57576fb1d97019e89e8d7bdf8a3b87c6c0e5580c) |
| [F] | Fixed Vulkan validation in the renderer and offscreen GPU tests. | [14c21966](https://github.com/aphelion105/northlight/commit/14c219663be7eeace5464870df5057ff977e4998) |
| [C] | Documented the December 22 Northlight 0.4.1 update. | [cc2eeed9](https://github.com/aphelion105/northlight/commit/cc2eeed98125f58f68dc7c7fcb61925f8847a082) |
| [C] | Included the Vulkan validation fix in the 0.4.1 release notes. | [4d5cb424](https://github.com/aphelion105/northlight/commit/4d5cb42475eb9dca753a18c862b8c2c0ed946f17) |
| [F] | Restored GI and shadows sooner after x86 scene changes. | [f600f5d1](https://github.com/aphelion105/northlight/commit/f600f5d126502bc7c11e2d556734bb8798d3e810) |
| [C] | Improved shadow flickering from point lights. | [f632285c](https://github.com/aphelion105/northlight/commit/f632285c9eeef19b99a98fd0f6e8d66c468d72f4) |

### 2026-12-23

23 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Kept actors in the actor mask when the world is drawn inline. | [b16d1163](https://github.com/aphelion105/northlight/commit/b16d116377362fe5ea6f1c355e04758db63895b9) |
| [F] | Fixed sky flicker and fog loss when looking up at the sky. | [e0a3f877](https://github.com/aphelion105/northlight/commit/e0a3f877ec21b3a443b251f3cbe458fc5623d3ac) |
| [F] | Fixed missing lantern light, player lamp shadows and fog banks. | [54096f42](https://github.com/aphelion105/northlight/commit/54096f429a48bf5b139d24577af57e481b7f89a0) |
| [F] | Drew clouds before fog so they fade with the rest of the sky. | [404564c9](https://github.com/aphelion105/northlight/commit/404564c9ffd25d6198bc6601574c67f463c1f73d) |
| [C] | Documented how to preserve per-run logs and close test clients before rebuilding. | [83b2e9fa](https://github.com/aphelion105/northlight/commit/83b2e9fa6fbfb05bd54acd7900900f4864d34087) |
| [C] | Logged heavy Vulkan diagnostics only when Diagnostic logging is on. | [2f229479](https://github.com/aphelion105/northlight/commit/2f229479d35eb5aa3d6a53f6baef4261983d948c) |
| [A] | Added human readable names for Vulkan debug views. | [92444794](https://github.com/aphelion105/northlight/commit/9244479474e10545897d520ed9f4e76a1caed984) |
| [C] | Moved GPU tests into their own folder. | [50c18571](https://github.com/aphelion105/northlight/commit/50c18571a4811875219d92d7c135297972e7a19a) |
| [C] | Renamed the ground shadow slider to “Round shadow strength (%)” to match the toggle. | [66c8f212](https://github.com/aphelion105/northlight/commit/66c8f212a34b7ddb8d3d218fb32d4942fbfe1e5d) |
| [F] | Restored light around Stormwind lamp posts. | [073efcdb](https://github.com/aphelion105/northlight/commit/073efcdb4a22191187f13db123658481c14be00f) |
| [A] | Added --agent to run_tests.py for concise reports on failed or skipped tests. | [e729ea3a](https://github.com/aphelion105/northlight/commit/e729ea3a02e53673bbcdd19f8266e379abce0389) |
| [A] | Made lit windows illuminate nearby surfaces. | [0d4e3298](https://github.com/aphelion105/northlight/commit/0d4e329818cf92d0f3d9a34c561f55c7de9caa31) |
| [A] | Added in-game light emitter tuning to the Vulkan overlay. | [372d12c5](https://github.com/aphelion105/northlight/commit/372d12c53a9ffe40f70f833144ff54ce41c81969) |
| [A] | Added requirements and a plan for matching Tideglass on Vulkan and D3D9. | [d323b57a](https://github.com/aphelion105/northlight/commit/d323b57a3fc7d9c136ea192687b63b84b0c69b16) |
| [C] | Extended the Vulkan layer water settings schema. | [a8bbde74](https://github.com/aphelion105/northlight/commit/a8bbde74ae363e4e8e3eb9159dfd7bf23c480f70) |
| [C] | Connected the Water panel to shared settings. | [19de31dd](https://github.com/aphelion105/northlight/commit/19de31ddc2ab19cd648aa17dbb8c48792e0ecb54) |
| [C] | Refreshed Tideglass frame settings and capture demand together. | [c25f9d41](https://github.com/aphelion105/northlight/commit/c25f9d41a9a677eb06a24b423d42d316b85f2bcf) |
| [C] | Updated lighting and water in Dalaran and reduced memory pressure on 32-bit clients. | [41a6082f](https://github.com/aphelion105/northlight/commit/41a6082f27a9b98807e557fc8fb4063577a28702) |
| [C] | Shared point face dependencies, far shadow retention and streaming policies across renderer hosts. | [bf08b7f2](https://github.com/aphelion105/northlight/commit/bf08b7f2f9c9015da9fec0e3e62fb1c127272182) |
| [C] | **Merge** · Merged aphelion105/main with the shared Dalaran renderer changes. | [12021bd3](https://github.com/aphelion105/northlight/commit/12021bd3b2f0e82d6e2c7e9922a1369a773bad1a) |
| [C] | Updated the 0.4.1 release notes for Dalaran lighting, water and shadows. | [a1615755](https://github.com/aphelion105/northlight/commit/a16157555a3eae83ca61b420e93715c926bac257) |
| [C] | Separated visible water, slime and magma coverage. | [4357c872](https://github.com/aphelion105/northlight/commit/4357c8727f9a958b967ee37b437fef8e0a4bc969) |
| [A] | Added a plan to measure and optimize Vulkan point lights. | [3ff45e4f](https://github.com/aphelion105/northlight/commit/3ff45e4fd14c856eedd5b523701820b74e6b3843) |

### 2026-12-24

32 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Matched Tideglass surface controls to D3D9. | [229d8ffc](https://github.com/aphelion105/northlight/commit/229d8ffc0e4cd5f3cbc38e0fa21426e9c1491f9e) |
| [C] | Smoothed liquid edges with shared FXAA. | [47d6b98f](https://github.com/aphelion105/northlight/commit/47d6b98f93b676306a195e79c2db8f8f742f8cca) |
| [C] | Split the Vulkan GPU test into smaller suites for separate runs. | [10f38468](https://github.com/aphelion105/northlight/commit/10f38468dd0a8b2fc0ba9e3e8f2ae3a23f8fafb9) |
| [C] | **Merge** · Merged liquid coverage with Tideglass scene lighting. | [a82b73b7](https://github.com/aphelion105/northlight/commit/a82b73b7a1bca2e191f94fbab4296859d60615e2) |
| [C] | **Merge** · Merged Vulkan lamp glints and FXAA without overwriting Tideglass lighting. | [77d2f4d5](https://github.com/aphelion105/northlight/commit/77d2f4d5ae251d7b8c0a6f9729a5bae58bdbf997) |
| [C] | Checked submerged AO and water sampler ownership and documented room lighting presets. | [ffc56698](https://github.com/aphelion105/northlight/commit/ffc56698bc8fbb6aeb60657a3be5c5cc305b3ce5) |
| [C] | Shared the WMO room assertion across Vulkan fixtures and checked the full texture creation method. | [4eb65d79](https://github.com/aphelion105/northlight/commit/4eb65d7959d1814cd9a9ad4605514178d6f60c37) |
| [F] | Fixed Tideglass crest ripples, open water blur and debug views. | [7983ab2f](https://github.com/aphelion105/northlight/commit/7983ab2fdce91d976d5a4eb1c67bca6a9aed98c2) |
| [A] | Added persistent Tideglass contact ripples. | [9848d705](https://github.com/aphelion105/northlight/commit/9848d7059c14b675cd094dac6aabdcc639a5591a) |
| [A] | Added a migration plan for the updated WowClient64 executable. | [0a85efa3](https://github.com/aphelion105/northlight/commit/0a85efa381bc639c49311f1678693ec074ecbb56) |
| [C] | Shared Tideglass reflection source selection. | [11e46d9c](https://github.com/aphelion105/northlight/commit/11e46d9ccc25b326864bdac8fb00eab1c30b73da) |
| [F] | Fixed random access denied errors when renaming new folders on Windows. | [887abe6e](https://github.com/aphelion105/northlight/commit/887abe6eb9cf7609b3e0e0babc48b147d9bc57b3) |
| [C] | **Merge** · PR #131 to fix random access denied errors when renaming new folders on Windows. | [e5661d77](https://github.com/aphelion105/northlight/commit/e5661d7727c38f62d1a75d8ecd0c7294a969df12) |
| [C] | Matched reflection reach and scaled sampling. | [93832e1d](https://github.com/aphelion105/northlight/commit/93832e1d32215ce0fd202b68d54689242dd5bf87) |
| [F] | Initialized contact ripples on a flat grid across drivers and logged why ripples may be unavailable. | [7e39b225](https://github.com/aphelion105/northlight/commit/7e39b2252b07c63a5438c8d1268bb11e4953d8f8) |
| [F] | Updated architecture tests for geometry admission, cloud noise, draw gates and shadow history. | [fb1100d2](https://github.com/aphelion105/northlight/commit/fb1100d24889a8a156a3d49348d3583a621b808d) |
| [C] | Updated test_memory_admission_probe.py to work on Windows too. | [79eebf98](https://github.com/aphelion105/northlight/commit/79eebf9873c52db4f92d1f8f689f3f1e5f4e7151) |
| [C] | Refreshed reflected scenery when world settings change. | [96d66a99](https://github.com/aphelion105/northlight/commit/96d66a99b9fc788b2d9d4b64b3585dc48b32fa9a) |
| [F] | Fixed actor reflections on moving water. | [7314cce6](https://github.com/aphelion105/northlight/commit/7314cce675154c83f573650406e30642c730b247) |
| [A] | Added moving ships to Tideglass reflections alongside characters and scenery. | [2fdf9fe8](https://github.com/aphelion105/northlight/commit/2fdf9fe8ad468e0cc7513f8670a7fb9fb6638d93) |
| [C] | Improved 10 slowest GPU tests taking over 200 seconds. | [ac05fa25](https://github.com/aphelion105/northlight/commit/ac05fa258cfd43788c85cc6a2c9ceb2ab1f35e61) |
| [F] | Fixed the lifetime of reflected scenery, ship loading and character contact with the waterline. | [e73f13f0](https://github.com/aphelion105/northlight/commit/e73f13f0e480f5fbf082e3e2e51d4d5b96a81f9e) |
| [C] | Applied regional slime styles in the Vulkan layer. | [7b87ce80](https://github.com/aphelion105/northlight/commit/7b87ce80e816dc6dc944b22bcddff6b70c0ce9b1) |
| [C] | Streamed shadow geometry in Dalaran under x86 memory pressure while preserving lighting and reflections. | [b6f6e839](https://github.com/aphelion105/northlight/commit/b6f6e839c8d1611d24569f7b80a31760648f3e03) |
| [C] | Refreshed 0.4.1 release notes and commit index for Dalaran and Tideglass. | [ed173e33](https://github.com/aphelion105/northlight/commit/ed173e331f5ea98ade1a7838c623acfef219d7ec) |
| [C] | Kept Tideglass foreground shaders within budget with one restore pass. | [a1755959](https://github.com/aphelion105/northlight/commit/a175595979d07289df6088ff769b6e89c6e36bea) |
| [C] | Exercised the capture folder rename on Python 3.9 and newer. | [b1f65950](https://github.com/aphelion105/northlight/commit/b1f659504ac359d88307e5959a43c4a5200e1f37) |
| [C] | **Merge** · PR #132 to keep Dalaran shadows and reflections under memory pressure and refresh 0.4.1. | [b7ece4ea](https://github.com/aphelion105/northlight/commit/b7ece4eafc399a811944d4aca80a62556fd8bd50) |
| [C] | Isolated magma shading and glow under Lava. | [9821634d](https://github.com/aphelion105/northlight/commit/9821634dbbfebaad7175d345e52ecc61bd2afa73) |
| [C] | Documented the transport cache and Vulkan lava controls for 0.4.1. | [2e244af7](https://github.com/aphelion105/northlight/commit/2e244af726e133f9d7c53efddc496904c4a47aa0) |
| [C] | Combined underwater lighting with reflected scenery for submerged views. | [c9dc4b48](https://github.com/aphelion105/northlight/commit/c9dc4b484f5082d7403ae70af2fb0bf07573fb25) |
| [C] | Clarified how to compare Vulkan visuals, controls and fallback behavior with D3D9. | [3e370cb9](https://github.com/aphelion105/northlight/commit/3e370cb99c04ef441289f0a165253f8dde8918e4) |

### 2026-12-25

18 commits, including 5 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Shared puddle wetness updates across renderers so rain accumulates and dries consistently. | [8f98a42b](https://github.com/aphelion105/northlight/commit/8f98a42bb53f6ee9c4e839552466d1a4a4c82ccb) |
| [A] | Added rain puddles on outdoor ground that can collect water. | [7ae26a62](https://github.com/aphelion105/northlight/commit/7ae26a622aec71947a9426b8ef2703ebabc2e108) |
| [A] | Added rain puddles to 32-bit and 64-bit D3D9 clients on native D3D9 and DXVK. | [8c5c83f3](https://github.com/aphelion105/northlight/commit/8c5c83f3f14ed1b323112cf59f3282f8e05bba56) |
| [C] | **Merge** · PR #134 for rain puddles on native D3D9 and DXVK. | [4a63eac5](https://github.com/aphelion105/northlight/commit/4a63eac5a566a1f3ff2b52aa35055bdc7f3d9e0b) |
| [F] | Kept rain streaks in front of puddles and reduced sunlight on water during storms. | [a7fcb3e3](https://github.com/aphelion105/northlight/commit/a7fcb3e31a552d2af98804ec06aa95eb6f19c385) |
| [C] | Made stormy water look duller and murkier. | [685b0375](https://github.com/aphelion105/northlight/commit/685b03752893eed7262ffcac91c42ff10c9e3593) |
| [C] | **Merge** · Merged the D3D9 puddle changes from main into the storm water work. | [23195a84](https://github.com/aphelion105/northlight/commit/23195a847e3545906184620d0a92f73d641c53c1) |
| [C] | Verified the client executable and evidence mode used for gameplay benchmarks. | [d292af5e](https://github.com/aphelion105/northlight/commit/d292af5eea4ebc681e03b8e6fa89f743aaeb0b5e) |
| [A] | Shared rain impacts, character ripples, shoreline data and puddle reflections across renderers. | [4e11fdd8](https://github.com/aphelion105/northlight/commit/4e11fdd822cc91a5e52cfe6c2f0cd67a09800e64) |
| [C] | **Merge** · PR #135 for Tideglass rain impacts, ripples and puddle reflections. | [2f901658](https://github.com/aphelion105/northlight/commit/2f901658b4d6c8d3491fee9d922c8ff145245814) |
| [A] | Added isolated Tideglass comparisons with settings and run records for each backend. | [b9c76d91](https://github.com/aphelion105/northlight/commit/b9c76d91fccd3366eb41980400a7bb7cdd896159) |
| [C] | Updated the 0.4.1 release notes for puddles, moving water and underwater lighting. | [0d2077d3](https://github.com/aphelion105/northlight/commit/0d2077d32778a9ae05e32abcc4252275de20c155) |
| [F] | Fixed writing Tideglass comparison settings on Python 3.9 by saving water.ini as UTF-8 bytes. | [22a33717](https://github.com/aphelion105/northlight/commit/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b) |
| [F] | Restored missing Tideglass water and corrected its lighting in the Vulkan layer. | [a29c40c6](https://github.com/aphelion105/northlight/commit/a29c40c6d6ac384967c75ff84d289981375a746e) |
| [C] | Reduced the time needed to run the GPU suite. | [fd214916](https://github.com/aphelion105/northlight/commit/fd214916f6a27fa825e798064b9af58357b2895f) |
| [C] | **Merge** · [PR #136](https://github.com/aphelion105/northlight/pull/136) for faster GPU tests. | [1c76a347](https://github.com/aphelion105/northlight/commit/1c76a3471f91396b360addf4385559d299b608fe) |
| [C] | Reduced the time needed for source tests. | [93931928](https://github.com/aphelion105/northlight/commit/93931928f0331f16fff328b482cc582c04ba0950) |
| [C] | **Merge** · [PR #137](https://github.com/aphelion105/northlight/pull/137) for faster source tests. | [1e629cf7](https://github.com/aphelion105/northlight/commit/1e629cf767ecc003222625dc2b2d2a079de66f06) |

### 2026-12-26

76 commits, including 8 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Made the performance monitor test work on Windows. | [06696ee7](https://github.com/aphelion105/northlight/commit/06696ee7ed51e76008c2d25cdff9fec4d5677272) |
| [C] | **Merge** · [PR #138](https://github.com/aphelion105/northlight/pull/138) for Windows performance monitor coverage. | [ba84dbc4](https://github.com/aphelion105/northlight/commit/ba84dbc42a76edc366507ee4e1f7c9b275be1bf4) |
| [A] | Added a benchmark starting position inside the Goldshire inn. | [c98dc797](https://github.com/aphelion105/northlight/commit/c98dc79720776bebfce500ebb7145ab2a2c78ffd) |
| [C] | **Merge** · [PR #139](https://github.com/aphelion105/northlight/pull/139) for the inn benchmark. | [233796c5](https://github.com/aphelion105/northlight/commit/233796c58bb53126e34f64e59f967257013c965e) |
| [A] | Added optional cleanup of merged PR branches and worktrees on Windows and Linux. | [7e3adbdc](https://github.com/aphelion105/northlight/commit/7e3adbdca5eda2b141052eb70bdf43effda8e776) |
| [C] | Reduced D3D9 effect preparation and skipped GTAO work below one texel on x86. | [35315da0](https://github.com/aphelion105/northlight/commit/35315da036815fc45c120b87917701ecb186b8d3) |
| [C] | Updated the fog and composite shader reference after validating soft shadows. | [74834bda](https://github.com/aphelion105/northlight/commit/74834bda48d36b84246856feb2918dc52397952a) |
| [C] | Documented Tideglass comparisons with DXVK and the resulting fixes. | [4bbd1280](https://github.com/aphelion105/northlight/commit/4bbd12806d60f5911a62b17b2c21877bc7762c50) |
| [C] | Tightened point shadow bounds for rigid bones and zero weights on x86. | [67c40f6d](https://github.com/aphelion105/northlight/commit/67c40f6d29acbc5520581493b4ab81eab88caf35) |
| [C] | Paired ASSAO High work and used single-channel Tideglass depth on x86 DXVK 3.2. | [be59993f](https://github.com/aphelion105/northlight/commit/be59993fc1460a23b950ddb07841ec82691bb71b) |
| [C] | Updated the Vulkan slime documentation. | [77a988da](https://github.com/aphelion105/northlight/commit/77a988da129486a0854d93116be5617fd5782391) |
| [C] | Enabled the reviewed Tideglass effects in the Vulkan layer. | [a5bcd4a1](https://github.com/aphelion105/northlight/commit/a5bcd4a1094fce5f2ac03cedfab56a9715460f48) |
| [C] | Updated the point light performance plan. | [f8f40b62](https://github.com/aphelion105/northlight/commit/f8f40b6273da6fab5569f43c44b4e179eb568352) |
| [C] | Clarified the CodeGraph instructions. | [e975e388](https://github.com/aphelion105/northlight/commit/e975e38842dd54124d1a4319ac0b3c9ba0435116) |
| [C] | Combined unchanged x86 model geometry and reused HDR submissions. | [9407a133](https://github.com/aphelion105/northlight/commit/9407a1337a180207ede6d0251137ac550e898876) |
| [A] | Reported CPU time for world recording and point shadows in Vulkan pacing logs. | [f42e92df](https://github.com/aphelion105/northlight/commit/f42e92dff1a428bc43cfc03922107d72866021ce) |
| [C] | Recorded Tideglass package verification. | [5a946ac2](https://github.com/aphelion105/northlight/commit/5a946ac22768c923e585aaf890c33f10fe13dfbb) |
| [C] | Skipped the last cutout depth replay on x86 when nothing reads it. | [d9e0ef9e](https://github.com/aphelion105/northlight/commit/d9e0ef9ecfc71638f00f40be5e3075f820658bd1) |
| [C] | Skipped fog scattering for empty actor lists on x86 DXVK 3.2. | [2b5c2bc0](https://github.com/aphelion105/northlight/commit/2b5c2bc058861376a9787cb42073f384c0c05364) |
| [C] | Updated the Vulkan feature comparison. | [88a94494](https://github.com/aphelion105/northlight/commit/88a94494cd7df00bf0803d39250333b9801cc25c) |
| [C] | Reused HDR lighting samples when choosing materials for dry surfaces on x86 DXVK. | [6e4cd0ed](https://github.com/aphelion105/northlight/commit/6e4cd0edcc7d501d6ed5eac5340e15c5c92a76a6) |
| [A] | Recorded completed and skipped point shadow work per timing window. | [e48a1257](https://github.com/aphelion105/northlight/commit/e48a125732847642266c0402372d1a5c0b560680) |
| [A] | Added GPU timings for individual point shadow stages in the Vulkan layer. | [3f2a4ac1](https://github.com/aphelion105/northlight/commit/3f2a4ac1f1127dfa764386a451c1c7462f16f05a) |
| [C] | Reduced pose work and skipped replay setup when normal maps were exhausted on x86. | [b77bf46f](https://github.com/aphelion105/northlight/commit/b77bf46f9168852fb883d89119adb0c3478bee95) |
| [C] | Reused edge samples and vectorized displacement subdivision on x86. | [946ca904](https://github.com/aphelion105/northlight/commit/946ca904cb6fddb735c8d8af46af469f80eb98f7) |
| [C] | Reused lighting distances for dry surfaces with HDR ridge lighting on x86. | [77739913](https://github.com/aphelion105/northlight/commit/77739913fa0efe96b1b5f29ba389df9ad134e62e) |
| [C] | Detected the running x64 client's state on D3D9, D3D11 and the Vulkan layer. | [f4fc849e](https://github.com/aphelion105/northlight/commit/f4fc849e36314c0916d9f6e8cfd99f5424f5075e) |
| [C] | Avoided repeated setup and fixture builds in GPU tests. | [0a8328ab](https://github.com/aphelion105/northlight/commit/0a8328abc36fd2e102b0f57d00950c3635ccfc81) |
| [C] | **Merge** · [PR #141](https://github.com/aphelion105/northlight/pull/141) for x64 client detection and GPU tests. | [1cba6599](https://github.com/aphelion105/northlight/commit/1cba659981cfb8f3b10a218adeee31b7884d209e) |
| [C] | Allowed longer x86 DXVK timing windows for Ratchet and crowded scenes. | [33920385](https://github.com/aphelion105/northlight/commit/33920385e8dab865b979f2aed7f7def78f77e00c) |
| [A] | Logged each stage of character shadow work for lamps in the Vulkan layer. | [474f2b17](https://github.com/aphelion105/northlight/commit/474f2b171361c441063ac605f5ef7ebc441e08e5) |
| [C] | **Merge** · Integrated the latest main branch changes. | [73d0d598](https://github.com/aphelion105/northlight/commit/73d0d598cf4ca1ad22e312776e1575082ffe2b42) |
| [C] | Read positions for characters near lamps in a single batch on Vulkan. | [08407550](https://github.com/aphelion105/northlight/commit/08407550a4722001eeadbee39291fd65a0a7d681) |
| [C] | Reused HDR model receivers between x86 diagnostic samples. | [b40bcf5c](https://github.com/aphelion105/northlight/commit/b40bcf5ccf99b50764ecf34101ce1f90b4780b3b) |
| [C] | Recorded CPU savings for lamp shadows in Duskwood. | [0c55f149](https://github.com/aphelion105/northlight/commit/0c55f1490f036e3cd8338a3c1dd440a170ec5a85) |
| [C] | Skipped characters outside every lamp's range in the Vulkan layer. | [b0c12278](https://github.com/aphelion105/northlight/commit/b0c122780e3ffde9c8c0c4353d2939c9880ecc23) |
| [C] | Graded the completed x86 DXVK HDR frame in place. | [d850c025](https://github.com/aphelion105/northlight/commit/d850c02598abcf2fb363dd7f50087a3ea338923b) |
| [F] | Preserved normals for alpha-tested models in x86 DXVK 3.2 HDR scenes. | [cc4db108](https://github.com/aphelion105/northlight/commit/cc4db108a418e9d50e3a27131b8fbc896107c0ca) |
| [C] | **Merge** · Integrated main before validating x86 D3D9 performance. | [c0167260](https://github.com/aphelion105/northlight/commit/c01672603ec137ad1a5e583ee85ca106da884e0a) |
| [C] | Updated shader, stream wake and point shadow tests. | [71d8ccd1](https://github.com/aphelion105/northlight/commit/71d8ccd167dd109ec7b47330a528238d55c26fdd) |
| [F] | Stabilized the x64 address pressure test across D3D9 driver mappings. | [2cffd0da](https://github.com/aphelion105/northlight/commit/2cffd0da3facfab39728346b8c08fec89faae74e) |
| [C] | Checked C++ memory use, replay and static shadow behavior. | [dfa116fa](https://github.com/aphelion105/northlight/commit/dfa116fa89ab1a6f3af0d65eac3c7e9cb8239720) |
| [C] | Isolated comparison runs, stock models and hardware startup in tests. | [e57d4f0b](https://github.com/aphelion105/northlight/commit/e57d4f0b4a89a0f07e386b32af32cf18a58b9185) |
| [C] | Recorded x86 gameplay measurements and shared light shader costs. | [b0deb9ad](https://github.com/aphelion105/northlight/commit/b0deb9ad9b21893cf847b13cc98399cb128548d4) |
| [C] | **Merge** · [PR #143](https://github.com/aphelion105/northlight/pull/143) for x86 D3D9 rendering costs. | [79208c09](https://github.com/aphelion105/northlight/commit/79208c09e6b956ca7f2f2dd798f421427145f18f) |
| [C] | **Merge** · Kept the integrated shader reference from the x86 changes. | [eb78a747](https://github.com/aphelion105/northlight/commit/eb78a7474ce30938eb75e7808bce16f4fb5db885) |
| [F] | Created each replay test workspace in its assigned output directory. | [7eca7b5e](https://github.com/aphelion105/northlight/commit/7eca7b5e64c44a7970ef6161ca2449d12491d05e) |
| [C] | Gave lamp and character shadow composition a dedicated pipeline. | [aaa72ba7](https://github.com/aphelion105/northlight/commit/aaa72ba78b7c49346baf2c1d90a5076b36f650ea) |
| [C] | Shared x86 D3D9 probe, mesh and shadow preparation across CPU cores. | [d56cd096](https://github.com/aphelion105/northlight/commit/d56cd096234812cb8caf5891645c9c243403108f) |
| [F] | Respected the replay output directory and CPU correctness setting. | [b69331f7](https://github.com/aphelion105/northlight/commit/b69331f7ece71e0bbc3206141959aa07607bbc07) |
| [C] | Allowed isolated GPU checks to share the game guard while keeping timing runs exclusive. | [89696c35](https://github.com/aphelion105/northlight/commit/89696c3555fb85e00a09f564f37bae6f81a5f37b) |
| [C] | Named x86 renderer threads and documented automatic CPU budgets. | [0a51a43b](https://github.com/aphelion105/northlight/commit/0a51a43b713931531b8f5ea82d7d23386d25a14b) |
| [C] | Checked SSE2 loads and GNU operand sizes in the DLL verifier. | [00696f0e](https://github.com/aphelion105/northlight/commit/00696f0e958b9d382ef7f186a7bbfcdf6d7ecf0b) |
| [F] | Matched floating point modes across x86 replay, geometry and shadow jobs. | [be9622be](https://github.com/aphelion105/northlight/commit/be9622bed072e3ef627212f2b5805c20062502a3) |
| [C] | Shared directional shadow updates across x86 workers. | [3c6ca16e](https://github.com/aphelion105/northlight/commit/3c6ca16e097e78cf09420e1ab7ceeb1c74ed30ef) |
| [C] | Overlapped late character selection with depth and material work on x86. | [f9f027ec](https://github.com/aphelion105/northlight/commit/f9f027ec13305a1c406857c73f72bc26b241fc18) |
| [F] | Synchronized watchdog tests with the stalled worker. | [7b27d67c](https://github.com/aphelion105/northlight/commit/7b27d67c7550caa8c26de56510b35cf616d6a237) |
| [C] | Updated draw and material adapters and stabilized parallel GPU builds. | [76b8995a](https://github.com/aphelion105/northlight/commit/76b8995aafb1065a0420353716c4ca7c8f992f0e) |
| [C] | Avoided a second copy of the selected characters on x86. | [e6a1c5cb](https://github.com/aphelion105/northlight/commit/e6a1c5cb701421e382cebf96c2519712f31d73c6) |
| [C] | Used more x86 workers for large lighting geometry builds. | [0fb30384](https://github.com/aphelion105/northlight/commit/0fb30384fe3ec42a127f3a611118e0a0110261be) |
| [C] | Shared displacement for animated models and verified worker handoff. | [03b15f79](https://github.com/aphelion105/northlight/commit/03b15f791fc3675fc25ff80f032199966738e56e) |
| [C] | Reused validated world draw state for HDR on x86 D3D9. | [9ab5e07a](https://github.com/aphelion105/northlight/commit/9ab5e07ab3d6d173bd33103d7e778e2076edc946) |
| [C] | Shared pose and material decoding across x86 lighting threads. | [7d84cea2](https://github.com/aphelion105/northlight/commit/7d84cea236b340421e1eab0b7b6d4e198eb5476f) |
| [C] | Traced distant indirect lighting probes in small cancellable groups on x86. | [a0d4e02f](https://github.com/aphelion105/northlight/commit/a0d4e02fa1c03d6084de2de8f816e5c42c2ac772) |
| [C] | Reused verified HDR state for opaque animated models on x86 DXVK. | [6f6ca8aa](https://github.com/aphelion105/northlight/commit/6f6ca8aa7c026db749f5588633eda3af3e363aa4) |
| [C] | **Merge** · [PR #142](https://github.com/aphelion105/northlight/pull/142) for renderer regression checks. | [e54e8202](https://github.com/aphelion105/northlight/commit/e54e82025808d152646c3c1b17ef53f332f7ac8e) |
| [C] | Reused prepared indirect lighting groups and preserved floating point modes. | [5af08440](https://github.com/aphelion105/northlight/commit/5af084403b60457acbb2d9da218cae916c888b98) |
| [C] | Built medium-sized character trees on the x86 lighting pool. | [a330ed22](https://github.com/aphelion105/northlight/commit/a330ed226ac88e47de3a69905327d4672c68ee04) |
| [C] | Checked pose handoff with the current material shader lookup. | [d0aee1ff](https://github.com/aphelion105/northlight/commit/d0aee1ffcb807055e313b096a749c312c6c08773) |
| [F] | Kept water visible at shallow angles and suppressed duplicate wading effects. | [53d05c37](https://github.com/aphelion105/northlight/commit/53d05c37fe0ad21fce9695924ee8d357eb3da65a) |
| [C] | Overlapped character shadow projection with x86 replay culling. | [40bda185](https://github.com/aphelion105/northlight/commit/40bda185f12a0ea32f0a1742e01cd4a0e61833ab) |
| [F] | Stopped terrain flickering above water. | [9119dba8](https://github.com/aphelion105/northlight/commit/9119dba8ab9f67aff5ab4d08f2b0fbdaeb524707) |
| [F] | Prevented invalid readings from turning fog black or green. | [1074630f](https://github.com/aphelion105/northlight/commit/1074630f926dbb22492a12cd8d751f7fdc55e9a9) |
| [C] | Checked cube projection masks and underwater glint suppression. | [a247942e](https://github.com/aphelion105/northlight/commit/a247942e3c41b26c83d6de36cfda7306fd9d511f) |
| [C] | Ordered independent point shadow replay ranges across x86 workers. | [73a28944](https://github.com/aphelion105/northlight/commit/73a28944a9f1418133d9aecf1dd38e1a88455b34) |
| [C] | Filtered cold model bounds before checking residency on x86. | [eb46a9a0](https://github.com/aphelion105/northlight/commit/eb46a9a0f820ca31f783445fa2f87f05dce8a846) |

### 2026-12-27

52 commits, including 16 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Reused held model state and skipped empty HDR overlay captures. | [a141014c](https://github.com/aphelion105/northlight/commit/a141014cde9819c34ddf02745d65ea946b0439a5) |
| [F] | Kept the displacement texture alive during synchronized model replay. | [8bb921cd](https://github.com/aphelion105/northlight/commit/8bb921cdf17364c242616b682ca06f5c0a1285b7) |
| [A] | Added an isolated 512-creature Westfall benchmark on x86 DXVK. | [6f2b633d](https://github.com/aphelion105/northlight/commit/6f2b633d6cc866d650bea77d8259ca15aab3b2ae) |
| [F] | Handled worker queue wraparound with unsigned distances. | [56ca6835](https://github.com/aphelion105/northlight/commit/56ca6835230b3ca95f46068beb98db753922f8c1) |
| [C] | Preferred less busy CPU sets for x86 DXVK replay on asymmetric caches. | [6aa7c770](https://github.com/aphelion105/northlight/commit/6aa7c77088c86b46b3d44ae299731de77593c16c) |
| [C] | Automated 64 renderer checks and isolated fixture builds. | [4bcb941b](https://github.com/aphelion105/northlight/commit/4bcb941be9b92ce94b06c4b99608c51570218acd) |
| [C] | **Merge** · Preserved physical boundaries in the shadow plan tests. | [9e8416a3](https://github.com/aphelion105/northlight/commit/9e8416a351d4a264cfd3a203987aecd3a6f85564) |
| [C] | Documented x86 multicore results and crowd performance limits. | [5963d1f1](https://github.com/aphelion105/northlight/commit/5963d1f1d752758c150bcac9c57d1a92499a77cd) |
| [C] | **Merge** · [PR #144](https://github.com/aphelion105/northlight/pull/144) for automated renderer checks. | [5bc38b3a](https://github.com/aphelion105/northlight/commit/5bc38b3af024a039595a13816f9041d49d15071a) |
| [C] | **Merge** · Integrated the automated tests and checked both private and untrusted height bindings. | [876cb03c](https://github.com/aphelion105/northlight/commit/876cb03c27f837c335bec6214f3ba56c2ac28da4) |
| [A] | Documented effect availability on all five renderer paths. | [91b59c53](https://github.com/aphelion105/northlight/commit/91b59c5347d9f995a7024be807453b4dc43e8957) |
| [C] | **Merge** · [PR #146](https://github.com/aphelion105/northlight/pull/146) for the renderer feature matrix. | [df614130](https://github.com/aphelion105/northlight/commit/df6141309c01bb7eb263449bc638c590e697377f) |
| [C] | **Merge** · Integrated the main branch documentation before validation. | [7460098f](https://github.com/aphelion105/northlight/commit/7460098fb0b38c4ea29aedf5615949c24091558d) |
| [C] | Checked the order of projection release, worker completion and rigid model cleanup. | [2bb39920](https://github.com/aphelion105/northlight/commit/2bb399200be656e14e01ae285283ffdfe96b3f3d) |
| [A] | Added light from windows at night on D3D9 and D3D11. | [b9dafed1](https://github.com/aphelion105/northlight/commit/b9dafed115cf28057d5a1b1ff201056ddfccfa61) |
| [C] | Reorganized the player changelog and added a chronological fork history. | [98bff252](https://github.com/aphelion105/northlight/commit/98bff2522ea573d647617b5f2b22166ac372b275) |
| [C] | **Merge** · [PR #147](https://github.com/aphelion105/northlight/pull/147) for window lighting at night. | [842d1cbf](https://github.com/aphelion105/northlight/commit/842d1cbfdb4f43d3c2eab1a52acabd1cb144c7a5) |
| [C] | **Merge** · [PR #148](https://github.com/aphelion105/northlight/pull/148) for the changelog and release history. | [c6223157](https://github.com/aphelion105/northlight/commit/c6223157e91cfad6f8f6f193df5a48599fbcb4d6) |
| [F] | Restored reflections of fog banks in Tideglass on Vulkan. | [bacce79a](https://github.com/aphelion105/northlight/commit/bacce79a00d1f02cbaef9918cdb7abfa9f51f634) |
| [A] | Added a colour correction preview and save option for both sky styles during setup. | [cbef7716](https://github.com/aphelion105/northlight/commit/cbef771691f8e18231e0b6e551659f6b7f718bd3) |
| [C] | **Merge** · [PR #149](https://github.com/aphelion105/northlight/pull/149) for colour profiles during first launch. | [7c6724a7](https://github.com/aphelion105/northlight/commit/7c6724a755f4af24d54c8247391aac511301a1ef) |
| [F] | Kept the frozen grass control independent of the model overlay API. | [62aed01b](https://github.com/aphelion105/northlight/commit/62aed01bf25a93a56017917dfa77a4581c3e9f75) |
| [C] | Limited test output and cleaned up disposable fixtures. | [7469b9b9](https://github.com/aphelion105/northlight/commit/7469b9b963c813bd9f7678779127a7d9221258a9) |
| [C] | **Merge** · [PR #150](https://github.com/aphelion105/northlight/pull/150) for test output cleanup. | [0b5ad000](https://github.com/aphelion105/northlight/commit/0b5ad0001f48f8d876dd13c19e118f6091b717e3) |
| [F] | Restored ground lighting from torches and lanterns carried by NPCs on Vulkan. | [073c8891](https://github.com/aphelion105/northlight/commit/073c8891da08d7ca9a5d7f9d642237c73f0d3238) |
| [C] | Explained the loss of light and shadows from carried torches. | [cc99c2cc](https://github.com/aphelion105/northlight/commit/cc99c2ccbeddb8941fb3107b181212304e3ac784) |
| [C] | **Merge** · [PR #145](https://github.com/aphelion105/northlight/pull/145) for multicore rendering on x86 D3D9. | [a9e210a3](https://github.com/aphelion105/northlight/commit/a9e210a328fb41a29bd359ca8396f3303466ae7f) |
| [C] | Shared CPU work across D3D9, D3D11 and Vulkan and updated the release notes. | [649b1f16](https://github.com/aphelion105/northlight/commit/649b1f1628acf015ca0dd5e3e83fca380d854a1d) |
| [A] | Made NPC torches editable under Light emitters and restored their shadows. | [3b06ed32](https://github.com/aphelion105/northlight/commit/3b06ed32e4abfa6d1627cf1c94963b5cbf17824a) |
| [C] | Explained why NPCs lost the shadows cast by their own torches. | [312afc7c](https://github.com/aphelion105/northlight/commit/312afc7c45ccdaf3f9a06ed63227e442013e254e) |
| [C] | **Merge** · Integrated the shared workers and documented Vulkan torch controls. | [6506015b](https://github.com/aphelion105/northlight/commit/6506015b75dd3e964cf8244240604e124c36d296) |
| [A] | Added CPU cost by effect family to the Vulkan performance page. | [bc81e15c](https://github.com/aphelion105/northlight/commit/bc81e15c94fa52864cf1fffe897e0ec77a3b81a9) |
| [C] | **Merge** · Integrated Vulkan performance counters and refreshed the release notes. | [fcbd780b](https://github.com/aphelion105/northlight/commit/fcbd780bf2c3ce4dc3c6039c8ab0f8e83c37ea0f) |
| [F] | Restored glass and glowing objects on Vulkan. | [d2ca7bfb](https://github.com/aphelion105/northlight/commit/d2ca7bfb08e962d3d2b8c4b6c50766655b58e75b) |
| [F] | Stabilized fog and outdoor model lighting during weather transitions. | [a4e139e2](https://github.com/aphelion105/northlight/commit/a4e139e27885ab3ae7effca066d5e620e65e7703) |
| [C] | **Merge** · [PR #151](https://github.com/aphelion105/northlight/pull/151) for weather transitions. | [84c81f00](https://github.com/aphelion105/northlight/commit/84c81f005e12937046cbf58d3123bef1cee266bc) |
| [A] | Added a scattering slider and brightened fog around point lights. | [bd14d747](https://github.com/aphelion105/northlight/commit/bd14d747d3ce5b43e7d1653b03760c53dbdc1938) |
| [A] | Added Reset to the CPU and GPU cost display. | [943023e2](https://github.com/aphelion105/northlight/commit/943023e216afcd973504b3e9716c2f6854dae4a0) |
| [C] | **Merge** · [PR #152](https://github.com/aphelion105/northlight/pull/152) for resetting performance counters. | [99398858](https://github.com/aphelion105/northlight/commit/993988587a17eb2ff06390c09df80bddb652cdf6) |
| [F] | Restored the game's character shadows when Northlight effects are off. | [9fe22ab0](https://github.com/aphelion105/northlight/commit/9fe22ab07245be8f23aa8620161b631cf0eb4ca0) |
| [F] | Repaired the Vulkan feature inventory test. | [1979e9ff](https://github.com/aphelion105/northlight/commit/1979e9fff33cf36183d3d02f7c76641d4858373f) |
| [C] | **Merge** · [PR #153](https://github.com/aphelion105/northlight/pull/153) for the Vulkan feature inventory. | [01faa07c](https://github.com/aphelion105/northlight/commit/01faa07c2cbb28922f2fafa06b25167bd7eb677c) |
| [F] | Matched indoor lighting on furniture and characters across D3D9, D3D11 and Vulkan. | [8a8dee26](https://github.com/aphelion105/northlight/commit/8a8dee26a7976f8c5dc5955536ab4b71977a62ce) |
| [C] | **Merge** · [PR #154](https://github.com/aphelion105/northlight/pull/154) for shared room lighting. | [0baec47e](https://github.com/aphelion105/northlight/commit/0baec47e5f18e4be4d5fc7f548975187f2ce7996) |
| [F] | Restored missing GPU timings and addressed low frame rates on Vulkan. | [3eb89d40](https://github.com/aphelion105/northlight/commit/3eb89d40826240b680938403a50376bafe12138a) |
| [C] | Paused Tideglass rendering when water leaves the view. | [45dfb5e9](https://github.com/aphelion105/northlight/commit/45dfb5e941ddde7eff793a4f847e46f0c3ab816f) |
| [F] | Restored files required by the build. | [5e021e00](https://github.com/aphelion105/northlight/commit/5e021e006d367437799413e56dd79489e2301528) |
| [C] | Searched the nearest scenery first for Tideglass reflections. | [cc71c16d](https://github.com/aphelion105/northlight/commit/cc71c16d34b9cad5060c97546b58307a3d1425c2) |
| [F] | Restored shadow reuse for small lamps on Vulkan. | [84c9d8e0](https://github.com/aphelion105/northlight/commit/84c9d8e01e8cf29835c59756e0efb7a2ea79042e) |
| [C] | Rejected distant lamp casters by their bounds before reading positions on Vulkan. | [458a3b7b](https://github.com/aphelion105/northlight/commit/458a3b7be9dc76fd080efbb03591a3f114fcfc8c) |
| [F] | Reduced lamp shadow flicker and unnecessary redraws on Vulkan. | [06b707f7](https://github.com/aphelion105/northlight/commit/06b707f7bb0811723f4c18fa05b65f6978be0118) |
| [A] | Added optional contact shadows to the Vulkan layer. | [8fee837d](https://github.com/aphelion105/northlight/commit/8fee837d9ce79f83f78eed509f81be98eb162a45) |

### 2026-12-28

69 commits, including 18 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Updated the release notes for indoor light, weather, contact shadows and Tideglass. | [7fc24785](https://github.com/aphelion105/northlight/commit/7fc2478534279543d2b5daad9338b99f7638fe4c) |
| [A] | Shared screen-space contact shadows across D3D9, D3D11 and Vulkan. | [82901248](https://github.com/aphelion105/northlight/commit/82901248333371aac335b78f676c9a8df35e787c) |
| [C] | Matched lamp lighting across D3D9, D3D11 and Vulkan in [PR #155](https://github.com/aphelion105/northlight/pull/155). | [34c4c3a3](https://github.com/aphelion105/northlight/commit/34c4c3a34dfd892e77549411e4b9a86133d4019f) |
| [C] | Documented shared lamp lighting and D3D11 fixes. | [67e5cf22](https://github.com/aphelion105/northlight/commit/67e5cf22acacd78f6130e27e1b3736ed82551e5e) |
| [A] | Added heat shimmer to Vulkan. | [c406d0ae](https://github.com/aphelion105/northlight/commit/c406d0ae7911dafa401cb0c2284d4bcbff827d5e) |
| [F] | Restored lava glow along distant shores on Vulkan. | [225b892a](https://github.com/aphelion105/northlight/commit/225b892ac880661f676e883696ac22d18fe0071d) |
| [F] | Smoothed close-up character lighting and self-shadowing on Vulkan. | [9ff946c0](https://github.com/aphelion105/northlight/commit/9ff946c0bdf34715977b1038d0dcc7d30d9b51a8) |
| [C] | Investigated daytime character shadow detail on D3D11. | [3038214d](https://github.com/aphelion105/northlight/commit/3038214d27aa8a5fd50266c37bf4c6b6aa15cb69) |
| [F] | Corrected blocky daytime shadows on players using ActorShadowDetail on Vulkan. | [3ef1b143](https://github.com/aphelion105/northlight/commit/3ef1b1438978fb71e142b1a914cdb7d7f8aec044) |
| [F] | Closed shadow gaps between character joints on Vulkan. | [f1aec26e](https://github.com/aphelion105/northlight/commit/f1aec26e449f485b6b37fc7e4335ecb431d55eb8) |
| [C] | **Merge** · [PR #156](https://github.com/aphelion105/northlight/pull/156) for detailed character shadows. | [f3d1c7c9](https://github.com/aphelion105/northlight/commit/f3d1c7c9ac7c3ff9818954e2e74f942febf2d6ff) |
| [F] | Removed torch light left behind by stale Vulkan draws. | [12ee6fbb](https://github.com/aphelion105/northlight/commit/12ee6fbb8a274697d67307aa9e5cb6f8ca3a0b2d) |
| [C] | **Merge** · [PR #157](https://github.com/aphelion105/northlight/pull/157) for light from patrolling torchbearers. | [babe5faa](https://github.com/aphelion105/northlight/commit/babe5faac0c6f85b52abf9ba8a45b8c33a8227fb) |
| [A] | Shared heat shimmer across D3D9, D3D11 and Vulkan. | [18565b97](https://github.com/aphelion105/northlight/commit/18565b97a4b3997de2b3aba7a88116326c42d3cc) |
| [C] | Shared character shadow bias and used posed normals for close-up lighting. | [6042158f](https://github.com/aphelion105/northlight/commit/6042158fd13991a54c98f6782b0bfebcd73a2308) |
| [F] | Rejected obsolete torch positions from empty draws and reused constant buffers. | [cedeab25](https://github.com/aphelion105/northlight/commit/cedeab25907b5f8068a064f99d87c17e0a49545a) |
| [A] | Projected moving light from water onto docks and canal walls on Vulkan. | [da0244d6](https://github.com/aphelion105/northlight/commit/da0244d6084fcc384ba99bad82f7e1c135c0313c) |
| [C] | **Merge** · Integrated the Vulkan water lighting settings with the heat controls. | [f9e5ba4c](https://github.com/aphelion105/northlight/commit/f9e5ba4c2e0bf160d02bfa28cbc50fd1ad6eacbd) |
| [F] | Stabilized glow, lamp shadows and distant scenery for batched objects in [PR #158](https://github.com/aphelion105/northlight/pull/158). | [5d0feb6a](https://github.com/aphelion105/northlight/commit/5d0feb6aa0e8e6cf64d8277f7efdf17bbd34aedb) |
| [F] | Kept shimmer from lava and burning scenery when local lights are off. | [bd22ba64](https://github.com/aphelion105/northlight/commit/bd22ba6487be05452b29be5ff98da596d235b5be) |
| [C] | Shared wall displacement across five renderers and reconciled sky and lens weather. | [4cc6e2ad](https://github.com/aphelion105/northlight/commit/4cc6e2ad4f2adc6e9655b12b77784014521509c7) |
| [C] | Recorded the 0.4.1 trailer plan and capture references. | [9281e9ce](https://github.com/aphelion105/northlight/commit/9281e9ce7240c40680c1da3a640a15da8606bf3d) |
| [A] | Shared refracted sunlight and reflected light on nearby walls and docks across all five renderers. | [c7855ee3](https://github.com/aphelion105/northlight/commit/c7855ee383713b11c8ee39cdb6462197f91872f7) |
| [C] | **Merge** · Integrated [PR #158](https://github.com/aphelion105/northlight/pull/158) and updated the Native Vulkan effects patch. | [17bfa449](https://github.com/aphelion105/northlight/commit/17bfa4494535f8fbc0599825537997f8ca747c3a) |
| [C] | Limited offscreen water capture to caustics and tested settings and pier lighting. | [90ee3d2f](https://github.com/aphelion105/northlight/commit/90ee3d2fc061212237746e90f587ab723b694e4f) |
| [F] | Preserved Vulkan render pass dependencies during wall texture uploads. | [b63e4238](https://github.com/aphelion105/northlight/commit/b63e42381f22849112994053e346f2ca62e32d89) |
| [C] | Matched the D3D11 pier test to the shipped caustic blend and clear value. | [ed5e8145](https://github.com/aphelion105/northlight/commit/ed5e814533047889b3223c3867865b7fd1214472) |
| [A] | Reflected sunlight onto canal bridges and dimmed it under clouds. | [d414846e](https://github.com/aphelion105/northlight/commit/d414846e208ff03b0bf5e0d288ca090bfcdb684e) |
| [C] | **Merge** · Shared bridge lighting and used measured water levels. | [635e6fc4](https://github.com/aphelion105/northlight/commit/635e6fc4c9db8e41d0db00226963bb845a2eda96) |
| [C] | **Merge** · [PR #159](https://github.com/aphelion105/northlight/pull/159) for shared heat shimmer and character lighting. | [a4f14611](https://github.com/aphelion105/northlight/commit/a4f14611926194bdf51fe60e6063895c5429d2bd) |
| [C] | **Merge** · Reconciled heat controls, hidden cloud textures and frame requirements. | [73d586f0](https://github.com/aphelion105/northlight/commit/73d586f08143be72571a4d4d237a80f41f962dfd) |
| [C] | Shared projected cloud light and current underwater shadows across Tideglass renderers. | [b22fb3e1](https://github.com/aphelion105/northlight/commit/b22fb3e12f582d20cd48bd0ebd983aaa9f6055d1) |
| [C] | Split underwater foam work on limited Shader Model 3 devices and tested near and far surfaces. | [ee264a52](https://github.com/aphelion105/northlight/commit/ee264a52b57d64f12f33bc2a87dcfb650cad7a36) |
| [F] | Excluded lava and slime from reflected sunlight and tested transitions back to water. | [a6d819dc](https://github.com/aphelion105/northlight/commit/a6d819dcc78def362b2b5eae4efa34eeffeb9315) |
| [F] | Separated visibility at the bottom from surface light and sampled detailed character shadows. | [da5a6291](https://github.com/aphelion105/northlight/commit/da5a6291f896ee7a71c757226c20fea34b85b2e3) |
| [C] | Covered batched lamp cleanup and unknown palettes in D3D9 tests for [PR #161](https://github.com/aphelion105/northlight/pull/161). | [8d6c7ae5](https://github.com/aphelion105/northlight/commit/8d6c7ae5192b9ea7889a8a6271411646f13b8aea) |
| [C] | Calculated surface, bottom and swimmer visibility separately using current character poses. | [b2122e3d](https://github.com/aphelion105/northlight/commit/b2122e3dea8a6fc5e8b0ac09b04078b39377eeca) |
| [C] | **Merge** · Matched Shader Model 3 receiver inputs on D3D9 and Native Vulkan. | [66246487](https://github.com/aphelion105/northlight/commit/662464874828b277144a6a99addddc070028ee7c) |
| [C] | **Merge** · Integrated the D3D9 scenery tests from [PR #161](https://github.com/aphelion105/northlight/pull/161). | [9bd5259a](https://github.com/aphelion105/northlight/commit/9bd5259a9ca511de16d878c0d771e9eb4b0be3e9) |
| [C] | Checked surface and bottom shadows in 25 offscreen Native Vulkan cases. | [303db4e6](https://github.com/aphelion105/northlight/commit/303db4e6721904de09b637157a382b0c5b1a6b91) |
| [F] | Used current shadows on the waterbed and detailed character shadows on D3D9 and D3D11. | [86960009](https://github.com/aphelion105/northlight/commit/869600096aac6aaef65a15be63fb3ab3b538bd05) |
| [C] | **Merge** · Connected waterbed and character shadows to both D3D9 hosts and D3D11. | [0c5dbc82](https://github.com/aphelion105/northlight/commit/0c5dbc82207d2ad3db3d71c508b22a00a3ff9b97) |
| [F] | Computed SDR contact bloom once from the completed Tideglass surface. | [bd1e3920](https://github.com/aphelion105/northlight/commit/bd1e3920896ace5d385a45a030e7aaa284b61142) |
| [C] | **Merge** · Integrated the single SDR contact bloom pass for the water surface. | [61d16153](https://github.com/aphelion105/northlight/commit/61d161538d8cfc812b113c7300720e464fa0b9da) |
| [C] | Disabled independent heat sources in the D3D9 test with all effects off. | [6ee4d612](https://github.com/aphelion105/northlight/commit/6ee4d6120091518fe6f88b89bf50d0b5927cea5b) |
| [C] | Added a ray tracing investigation. | [14aacd79](https://github.com/aphelion105/northlight/commit/14aacd7945789f9f8b27f8e938a0f54c563424d4) |
| [C] | **Merge** · [PR #160](https://github.com/aphelion105/northlight/pull/160) for wall displacement, weather fixes and water caustics across renderers. | [82c01020](https://github.com/aphelion105/northlight/commit/82c01020fc547877b1c49467bf0d3fa13c062c77) |
| [C] | Documented the Vulkan ray tracing plan. | [92da8c0f](https://github.com/aphelion105/northlight/commit/92da8c0f2b9bdf86792563a4d7ec3ec837da3db1) |
| [C] | **Merge** · Integrated the current main branch. | [6ee0911d](https://github.com/aphelion105/northlight/commit/6ee0911dfa05af5520e312b7b6677bb6bcf69bda) |
| [C] | Shared atmosphere profiles and preserved aurora emission across renderers. | [517e0baa](https://github.com/aphelion105/northlight/commit/517e0baa4537a06e732819cbf4d75a396fefa53a) |
| [C] | Updated the reflection search, shoreline and Vulkan ray query plans. | [f61ca03f](https://github.com/aphelion105/northlight/commit/f61ca03fd0c88b530ceac3c409360dbc6b79f905) |
| [C] | Stopped reflection rays at fog or closer scenery and limited the hit pass to debug views. | [48bc7a9f](https://github.com/aphelion105/northlight/commit/48bc7a9f58346e820051aa1df87dc747658b4b20) |
| [C] | **Merge** · [PR #162](https://github.com/aphelion105/northlight/pull/162) for reflection costs in fog. | [a6f85b80](https://github.com/aphelion105/northlight/commit/a6f85b806a8744d5810ade7627c9865157f3bf95) |
| [F] | Prevented duplicate glow over authored fog and restored HDR GPU checks. | [5e83ffc6](https://github.com/aphelion105/northlight/commit/5e83ffc67833662aae2b29076566fd8171f7c272) |
| [C] | **Merge** · Integrated main into the atmosphere changes. | [cc300413](https://github.com/aphelion105/northlight/commit/cc3004133187c2bb2ae28e71710c84694d43a237) |
| [C] | Checked shared Vulkan fog settings and preserved other post effects. | [ade42521](https://github.com/aphelion105/northlight/commit/ade42521c347761ac651503bf5ad1462fdc60cc5) |
| [C] | Recorded the baseline and cost breakdown for Tideglass scenery searches. | [1313275f](https://github.com/aphelion105/northlight/commit/1313275fcd14b928c2ec16d23d6108f84f29839a) |
| [F] | Kept HDR bloom in the linear composite and checked both fog sources. | [e6b85c87](https://github.com/aphelion105/northlight/commit/e6b85c8724061550fe50c36d7100fbe6f9c3b48c) |
| [C] | Paired bounding boxes in the static reflection tree and checked the result against the original. | [9ce2a49d](https://github.com/aphelion105/northlight/commit/9ce2a49d44d402bae0900ebdf5439b0f452776c6) |
| [F] | Preserved the high-precision sky through contact shading and surface-only water draws. | [c175a43c](https://github.com/aphelion105/northlight/commit/c175a43c0e0a485294432bcf87d3d2f2a54301c2) |
| [C] | **Merge** · [PR #163](https://github.com/aphelion105/northlight/pull/163) for atmospheric lighting, bloom and HDR sky emission. | [aae2c986](https://github.com/aphelion105/northlight/commit/aae2c98612ad867bcd30a4cf37100a3d4cac156b) |
| [C] | Searched paired bounding boxes for reflected scenery. | [a662126e](https://github.com/aphelion105/northlight/commit/a662126ec379ff8a2bde1751c69b234d62cb1800) |
| [C] | Matched volumetric shadows and HDR aurora brightness across renderers in [PR #164](https://github.com/aphelion105/northlight/pull/164). | [854e2a29](https://github.com/aphelion105/northlight/commit/854e2a29f56de4d30eac206714e8360d80a6b808) |
| [A] | Allowed custom start positions and map overrides in the gameplay benchmark. | [5b2bab62](https://github.com/aphelion105/northlight/commit/5b2bab62686b308c84aaf3a82de0deacfb38875e) |
| [F] | Repaired the custom spawn tests on Linux. | [c936ad6a](https://github.com/aphelion105/northlight/commit/c936ad6a88f199c382fbd39f112d140cdd3eabc0) |
| [C] | **Merge** · [PR #165](https://github.com/aphelion105/northlight/pull/165) for custom benchmark coordinates. | [1f6416a6](https://github.com/aphelion105/northlight/commit/1f6416a673fb878f9398c1c842fd8514a03dac30) |
| [C] | Documented why the separate reflection triangle data layout was dropped. | [abee3c5b](https://github.com/aphelion105/northlight/commit/abee3c5b2d72e8b015a11684a0dc601650837eba) |
| [C] | **Merge** · [PR #166](https://github.com/aphelion105/northlight/pull/166) for the Tideglass reflection search. | [1dcf8054](https://github.com/aphelion105/northlight/commit/1dcf80541e6026120f174ccb13dfd1ea6028b030) |
| [C] | Updated HDR, Vulkan presentation and per-pass timing in [PR #167](https://github.com/aphelion105/northlight/pull/167). | [dcdc00b0](https://github.com/aphelion105/northlight/commit/dcdc00b070b6e317fcc7cab9a2d9eda8fde1f0e5) |

### 2026-12-29

10 commits, including 1 merge · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [C] | Shared HDR metering and performance diagnostics across renderers in [PR #168](https://github.com/aphelion105/northlight/pull/168). | [7cd874a1](https://github.com/aphelion105/northlight/commit/7cd874a1e548bf84109c11340dc496144849fd22) |
| [F] | Corrected Tideglass resource lifetimes and reduced rendering and streaming work in [PR #173](https://github.com/aphelion105/northlight/pull/173). | [1b00bcda](https://github.com/aphelion105/northlight/commit/1b00bcda0849eb5d55331c176c82df756a1beccd) |
| [C] | Recorded 31 performance and correctness review items in [PR #175](https://github.com/aphelion105/northlight/pull/175). | [af645881](https://github.com/aphelion105/northlight/commit/af645881f358503f28ff80c1a23a2217d6f3ecab) |
| [C] | Built fixtures in parallel and reused verified local test results in [PR #174](https://github.com/aphelion105/northlight/pull/174). | [7e9320ad](https://github.com/aphelion105/northlight/commit/7e9320ad374f56331291f56e7c92cfe372ac50bd) |
| [C] | Extended local result reuse to 458 audited test scripts in [PR #176](https://github.com/aphelion105/northlight/pull/176). | [5dd6577d](https://github.com/aphelion105/northlight/commit/5dd6577d9e1c17597738288990d3f5710ce15f92) |
| [C] | Shared GPU test work and made prototype suites optional in [PR #177](https://github.com/aphelion105/northlight/pull/177). | [24d49ac6](https://github.com/aphelion105/northlight/commit/24d49ac66dc4699f22d6abc72cd3a4ba6d5ef975) |
| [F] | Preserved HDR lighting, emission and alpha across renderers in [PR #178](https://github.com/aphelion105/northlight/pull/178). | [3a2f8d6a](https://github.com/aphelion105/northlight/commit/3a2f8d6ab924528167b1dc6f9df1a447d99f90d9) |
| [C] | Added the Tideglass performance review plan. | [ec54419f](https://github.com/aphelion105/northlight/commit/ec54419fbbe5049369d11673890a61a47f30b5d9) |
| [A] | Added hover descriptions to the settings controls. | [822338e2](https://github.com/aphelion105/northlight/commit/822338e2e72c3e3ccf857a6ebd426dcb4b743633) |
| [C] | **Merge** · [PR #179](https://github.com/aphelion105/northlight/pull/179) for in-game control descriptions. | [092780aa](https://github.com/aphelion105/northlight/commit/092780aad3e5e7fd08f95e21d7360dc12e93a140) |

### 2026-12-30

29 commits, including 4 merges · [Back to dates](#northlight-041-commit-history)

| Type | Change | Commit |
| --- | --- | --- |
| [F] | Kept frame data with its scene, grouped probe updates and recovered from failed rendering work in [PR #180](https://github.com/aphelion105/northlight/pull/180). | [4b55bedb](https://github.com/aphelion105/northlight/commit/4b55bedb0fb025fb3608f95af1d261c562e70103) |
| [C] | Updated the player changelog, renderer support and 0.4.1 release notes in [PR #181](https://github.com/aphelion105/northlight/pull/181). | [2dd62d1d](https://github.com/aphelion105/northlight/commit/2dd62d1dbf71d2d74fa49189300b58af6dd912ad) |
| [A] | Added a bounded terrain height and distance field for Vulkan shorelines. | [8abe7aa6](https://github.com/aphelion105/northlight/commit/8abe7aa664c605eb91e92ec10c4787935b61287b) |
| [A] | Shared wave motion along the waterline. | [5138be96](https://github.com/aphelion105/northlight/commit/5138be96c3ae59aa4bc94355ea9ac4f017ef458e) |
| [A] | Added shoreline visibility masks and shallow-water retreat on Vulkan. | [823fa366](https://github.com/aphelion105/northlight/commit/823fa3660ae6eab465470d93fb7036eed5a8a255) |
| [F] | Corrected shoreline mask replay, capture gating and foam fading over caustics. | [346a8d31](https://github.com/aphelion105/northlight/commit/346a8d31a6731b510bc7f8fb2b9f51f82d5ce892) |
| [A] | Drew the advancing wave over exposed terrain on Vulkan. | [0294ca99](https://github.com/aphelion105/northlight/commit/0294ca992c6fc1bb2bcf31fb59c45e3313063aca) |
| [A] | Enabled moving shorelines on Vulkan and added GPU tests. | [f4777708](https://github.com/aphelion105/northlight/commit/f47777080fc3217c149b958b78003537a9d56a81) |
| [C] | Tuned wave motion and checked beaches in the Vulkan client. | [38b8b36a](https://github.com/aphelion105/northlight/commit/38b8b36a0c9eb4b017dd3e3738a404374a7ca2ec) |
| [F] | Removed a duplicate default argument in the depth mask code. | [8edc2653](https://github.com/aphelion105/northlight/commit/8edc265304bc9a9703a448da518078a9e2b63163) |
| [F] | Disabled shoreline capture in Vulkan water debug views and restored line endings. | [bd936619](https://github.com/aphelion105/northlight/commit/bd93661938b6fe800c3804bd1c4a9b815b93dfb2) |
| [C] | **Merge** · [PR #169](https://github.com/aphelion105/northlight/pull/169) for moving shorelines on the Vulkan layer. | [74413696](https://github.com/aphelion105/northlight/commit/74413696ec1a8ee856a652e3c8df23e0c8eef2f4) |
| [A] | Added visibility bitmask ambient occlusion on D3D11 and the Vulkan layer. | [6cd96377](https://github.com/aphelion105/northlight/commit/6cd963776064053b672a51003ad9ebaa58ae7d3f) |
| [C] | Updated the D3D9 pipeline reference for the VBAO fallback. | [335082e7](https://github.com/aphelion105/northlight/commit/335082e7ce8497338b8cdf34da25809b05f48de5) |
| [A] | Shared beach waves, retreat and drying sand across all five renderers. | [49f468d1](https://github.com/aphelion105/northlight/commit/49f468d19d027426213811e7500c5f31dde0fe3a) |
| [C] | **Merge** · [PR #182](https://github.com/aphelion105/northlight/pull/182) for optional VBAO. | [3a95ac9c](https://github.com/aphelion105/northlight/commit/3a95ac9cdf75cab0352e8e92e8c507b82c3badec) |
| [F] | Preserved fog on exposed sand and respected regional slime at the D3D11 shoreline. | [201d4436](https://github.com/aphelion105/northlight/commit/201d4436c787c40b46ecf7deab9eba96098c45b5) |
| [F] | Kept the standard Vulkan ambient occlusion pass outside moving shorelines. | [c9167b3c](https://github.com/aphelion105/northlight/commit/c9167b3cd6a19374ae64625af0a972fed7330d33) |
| [C] | **Merge** · Integrated VBAO into the shared shoreline changes. | [1528edbb](https://github.com/aphelion105/northlight/commit/1528edbbc4b6d06f578c95e864e5258d2f95fa4d) |
| [F] | Corrected menu labels for presets and numeric ambient occlusion overrides. | [620d0e06](https://github.com/aphelion105/northlight/commit/620d0e06ab9da1516aeba88f250db468abb4cdad) |
| [C] | **Merge** · [PR #183](https://github.com/aphelion105/northlight/pull/183) for moving shorelines on all renderers. | [de94f91c](https://github.com/aphelion105/northlight/commit/de94f91c8a369ebe2beda91f6cbb5a26eb8bde34) |
| [C] | Completed the tagged comparison with 0.3.218.17 in [PR #184](https://github.com/aphelion105/northlight/pull/184). | [07570a1d](https://github.com/aphelion105/northlight/commit/07570a1d2f0acf729bbfd477eb471420adc639cc) |
| [C] | Added navigation targets to the GitHub release notes in [PR #185](https://github.com/aphelion105/northlight/pull/185). | [22857f96](https://github.com/aphelion105/northlight/commit/22857f96a2aa5828e0b87c2f49f0aa157d6e4a06) |
| [C] | Included moving shorelines and VBAO in the 0.4.1 release notes, player changelog and renderer matrix in [PR #186](https://github.com/aphelion105/northlight/pull/186). | [6fc7a635](https://github.com/aphelion105/northlight/commit/6fc7a635d2f6822c37472bcf8fa7738e3ac7458a) |
| [A] | Added VBAO to both D3D9 editions and Native Vulkan using the same shader as D3D11 and the Vulkan layer. | [206951b8](https://github.com/aphelion105/northlight/commit/206951b84f38111ec27198f0af8d7725d84abdf4) |
| [C] | Updated AO, shadows and water presets, added shore wave controls and fixed preset overrides in D3D11 setup. | [6a156593](https://github.com/aphelion105/northlight/commit/6a156593cd663d4ab7bc40fec15407fa41717790) |
| [C] | Shortened the [release summary](whats-new-0.4.1.md) and verified the Quality contact shadow default against explicit settings in both Vulkan lighting paths. | [28c1d033](https://github.com/aphelion105/northlight/commit/28c1d033fda5b3357e45e1a0bf929e1b19225076) |
| [C] | Verified which water settings the D3D9 menu saves when players choose Quality or skip setup. | [7109274f](https://github.com/aphelion105/northlight/commit/7109274fb59ad003f207ed6ec2a18abec745dcfe) |
| [F] | Restored world camera detection on newer x64 D3D9 clients and checked that invalid matrices still fail validation. | [`v0.4.1`](https://github.com/aphelion105/northlight/tree/v0.4.1) |

[Back to dates](#northlight-041-commit-history) · [Player changelog](../changelog.md)
