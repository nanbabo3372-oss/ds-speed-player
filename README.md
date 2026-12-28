# DS 배속 플레이어

사파리에서 돌아가는 DS·GBA 에뮬레이터. 게임은 2·3·4배속, 음악은 원래 속도. [NooDS](https://github.com/Hydr8gon/NooDS) `4cb1439` 기반, GPLv3.

- `core/src/core/hle/seq_player.*` — 게임이 ARM7 사운드 드라이버에 보내는 명령을 엿보고 음악을 실제 시간 기준으로 따로 연주
- `core/src/core/hle/gba_player.*` — GBA 게임의 표준 음악 드라이버를 실제 시간에 맞춰서만 실행
- `core/src/ui/web/main.cpp` — 브라우저용 C API와 소리 전환
- `site/` — 웹앱. 이 폴더를 그대로 HTTPS로 올리면 됨 (예: GitHub Pages). 홈 화면 설치와 오프라인 실행 지원
- `build.sh` — Emscripten SDK가 PATH에 있을 때 `site/noods.{js,wasm}`을 다시 빌드

한계: 녹음된 음악을 스트리밍하는 게임은 배속 중 그 음악이 나오지 않고, 공용 드라이버를 쓰지 않는 게임은 음악이 끊겨 들린다.

치트: 게임별로 추가하고 켜고 끈다. DS는 액션 리플레이(`action_replay.cpp`), GBA는 코드브레이커, 게임샤크/액션 리플레이 v1~v3, `주소:값`(`gba_cheats.cpp`)을 알아서 구분하고 암호도 푼다. ROM을 바꾸는 코드는 끄면 원래대로 돌아간다. 실제 기기의 버튼을 눌러야 하는 코드는 지원하지 않는다. 암호 표와 푸는 방법은 mGBA(MPL 2.0)에서 가져왔다.

패치: 게임 관리 메뉴에서 `.bps`나 `.ips` 파일을 고르면 패치한 게임을 목록에 새로 만들고 세이브를 복사한다. 원본 게임은 그대로 둔다.

저장: 게임, 게임 안 세이브, 상태 저장(게임당 3칸)은 브라우저의 IndexedDB에 있다. Claude 아티팩트로 열면 세이브만 `db` 기능의 `data/users/<id>/` 아래에도 압축해 백업한다. 다른 곳에 올리면 백업 없이 동작한다.
