# fdstat: toybox 팀 프로젝트

[toybox](https://landley.net/toybox) 포크에서 **파일 디스크립터(FD) 사용량을 보여주는 `fdstat` 명령**을 새로 만들고,
관련된 toybox 명령들의 버그 수정·기능 추가·테스트 작성을 진행한 팀 프로젝트입니다. (팀원: 김건우, 나주한)

**➡ 프로젝트 문서와 결과: [FDSTAT.md](https://github.com/Geon-NI/toybox/blob/dev/FDSTAT.md)**

| 항목 | 내용 |
|---|---|
| 상태 | 계획한 작업 14개 모두 완료 |
| 새 명령 | [`fdstat`](https://github.com/Geon-NI/toybox/blob/dev/toys/pending/fdstat.c), [`column`](https://github.com/Geon-NI/toybox/blob/dev/toys/pending/column.c), [`envsubst`](https://github.com/Geon-NI/toybox/blob/dev/toys/other/envsubst.c) |
| 기능 추가 | `swapon -a`, `sysctl --system`, `/proc` 공용 라이브러리 [`lib/proc.c`](https://github.com/Geon-NI/toybox/blob/dev/lib/proc.c) |
| 버그 수정 | vmstat, netstat, lsof, pwdx, swapoff, ipcs, ulimit, getopt, patch, mkpasswd, find, sed 등 약 20건 |
| 테스트 | 약 330개 추가, 모든 변경은 [팀 CI](https://github.com/Geon-NI/toybox/blob/dev/.github/workflows/team-ci.yml) 통과 후 merge |

```sh
make defconfig                     # 새로 받은 소스에서 처음 한 번 실행
make fdstat && ./fdstat --help      # fdstat 하나만 빌드
make test_fdstat                    # 테스트
```

- 원본 toybox 대비 변경 전체: [master...dev 비교](https://github.com/Geon-NI/toybox/compare/master...dev)
- 작업 이력: [이슈](https://github.com/Geon-NI/toybox/issues?q=is%3Aissue) · [PR](https://github.com/Geon-NI/toybox/pulls?q=is%3Apr)
- 원본 toybox 소개: [README](https://github.com/Geon-NI/toybox/blob/dev/README)
