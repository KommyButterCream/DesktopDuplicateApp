# DesktopDuplicateApp

DesktopDuplicateApp은 DXGI Desktop Duplication으로 데스크톱 화면을 캡처하고 Direct3D 11 공유 텍스처로 표시하는 C++20 기반 Windows 뷰어입니다. 기본 캡처 대상은 출력 인덱스 `0`이며 목표 프레임 속도는 60 FPS입니다. 창 크기를 바꾸면 미리보기 크기만 달라지고 캡처 해상도는 유지됩니다.

## 빌드

Visual Studio 2026에서 **C++를 사용한 데스크톱 개발** 워크로드와 MSVC v145, Windows 10.0 SDK를 설치합니다. 앱을 실행하려면 데스크톱 복제를 지원하는 디스플레이와 사용자가 로그인한 Windows 데스크톱 세션이 필요합니다.

### 저장소 배치

솔루션은 상대 경로로 모듈을 참조합니다. 앱과 모듈 저장소를 같은 작업 폴더 아래에 다음 구조로 배치합니다.

```text
Workspace/
├── Applications/
│   └── DesktopDuplicateApp/
│       └── DesktopDuplicateApp.sln
└── Module/
    ├── Core/
    ├── D3D11Engine/
    ├── D3D11DuplicateEngine/
    └── D3D11ImageView/
```

| 모듈 | 역할 |
| --- | --- |
| `Core` | 도형 타입 등 ImageView가 사용하는 헤더를 제공합니다. |
| `D3D11Engine` | 장치 관리와 렌더링을 담당하는 정적 라이브러리 `D3D11Engine.lib`를 빌드합니다. |
| `D3D11DuplicateEngine` | 화면 캡처 DLL을 빌드하고 공유 텍스처 풀을 관리합니다. |
| `D3D11ImageView` | 뷰어 DLL을 빌드하고 자식 창에 미리보기를 그립니다. |

### 빌드 및 배포

Visual Studio에서 [DesktopDuplicateApp.sln](DesktopDuplicateApp.sln)을 열고 플랫폼을 **x64**, 구성을 **Debug** 또는 **Release**로 선택한 뒤 솔루션을 빌드합니다. 개발자 PowerShell을 사용한다면 저장소 루트에서 아래 명령을 실행합니다.

```powershell
msbuild DesktopDuplicateApp.sln /p:Configuration=Debug /p:Platform=x64
msbuild DesktopDuplicateApp.sln /p:Configuration=Release /p:Platform=x64
```

빌드 결과는 구성에 따라 `bin\x64\Debug\` 또는 `bin\x64\Release\`에 생성됩니다. 다른 PC로 배포할 때는 같은 구성의 파일 세 개를 한 폴더에 복사합니다.

- `DesktopDuplicateApp.exe`
- `D3D11DuplicateEngine.dll`
- `D3D11ImageView.dll`

`D3D11Engine.lib`는 빌드할 때 정적으로 링크하므로 따로 배포할 필요가 없습니다.

## 실행

```powershell
.\bin\x64\Release\DesktopDuplicateApp.exe
```

미리보기 창의 초기 크기는 1280 × 800입니다. 콘솔에는 5초마다 캡처 해상도와 누적 프레임 수가 표시됩니다. `stats`를 입력하면 현재 통계를 바로 확인할 수 있습니다.

- `copied`는 뷰어가 GPU 복사 명령을 제출하고 공유 텍스처 접근 권한을 반환한 프레임 수입니다.
- `presented`는 뷰어가 화면에 표시한 새 공유 프레임 수입니다. 같은 프레임을 다시 그릴 때는 증가하지 않습니다.

종료하려면 콘솔에 `quit`를 입력하거나 Ctrl+C를 누르거나 미리보기 창을 닫습니다.

## 캡처 및 화면 표시 검증

데스크톱 화면이 활성화된 상태에서 아래 명령을 하나씩 실행합니다. 검증 모드에서는 작은 미리보기 창이 열리고 검사가 끝나면 앱이 자동으로 종료됩니다.

```powershell
.\bin\x64\Debug\DesktopDuplicateApp.exe --verify
.\bin\x64\Release\DesktopDuplicateApp.exe --verify
```

첫 프레임이 표시되면 앱이 창 크기를 480 × 320에서 640 × 400으로 변경합니다. 이후 표시된 프레임 수가 3개 이상 늘어나는지 확인합니다. 검증 루프의 제한 시간은 12초입니다.

| 결과 | 콘솔 출력 | 종료 코드 |
| --- | --- | --- |
| 성공 | `PASS capture, presentation, resize and shutdown` | `0` |
| 실패 | 오류를 나타내는 HRESULT 값 | `1` |

## 프레임 소유권과 종료 순서

[DesktopDuplicateApp.cpp](DesktopDuplicateApp/DesktopDuplicateApp.cpp)는 여러 스레드가 즉시 컨텍스트에 동시에 접근하지 않도록 캡처 장치를 설정합니다. 캡처 스레드를 시작하기 전에 텍스처 풀의 공유 핸들을 ImageView에 한 번 등록합니다.

프레임을 제출할 때는 풀 세대 번호, 슬롯 인덱스, 프레임 순번만 전달합니다. 렌더 스레드가 `SubmitTextureFrame` 호출이 끝나기 전에 프레임을 반환할 수 있으므로 앱은 호출 전에 `FrameLease`를 보관합니다. 뷰어가 프레임을 반환할 때까지 캡처 엔진은 해당 슬롯을 재사용할 수 없습니다. 처리에 실패한 슬롯은 앱이 종료될 때까지 재사용하지 않습니다.

[main.cpp](DesktopDuplicateApp/main.cpp)는 창 메시지, 콘솔 명령, 검증 루프를 처리합니다. 앱을 종료할 때는 캡처를 멈추고 텍스처 풀 등록을 해제한 뒤 뷰어를 종료합니다. 남은 프레임 사용권을 모두 반납한 후 캡처 자원을 해제합니다.
