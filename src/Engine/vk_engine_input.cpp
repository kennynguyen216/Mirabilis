#include "vk_engine.h"

#include <SDL.h>
#include "env_flags.h"
#include <fstream>
#include <filesystem>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "ImGuizmo.h"

namespace {
std::optional<mirabilis::scripting::Key> script_key(SDL_Keycode key) {
    using mirabilis::scripting::Key;
    switch (key) {
        case SDLK_w: return Key::W; case SDLK_a: return Key::A;
        case SDLK_s: return Key::S; case SDLK_d: return Key::D;
        case SDLK_SPACE: return Key::Space;
        case SDLK_LCTRL: case SDLK_RCTRL: return Key::Control;
        case SDLK_LSHIFT: case SDLK_RSHIFT: return Key::Shift;
        case SDLK_e: return Key::E; case SDLK_f: return Key::F;
        case SDLK_q: return Key::Q; case SDLK_r: return Key::R;
        case SDLK_ESCAPE: return Key::Escape; case SDLK_RETURN: return Key::Enter;
        case SDLK_UP: return Key::Up; case SDLK_DOWN: return Key::Down;
        case SDLK_LEFT: return Key::Left; case SDLK_RIGHT: return Key::Right;
        default: return std::nullopt;
    }
}
}

bool VulkanEngine::process_event(const SDL_Event& e)
{
    // Close the window when the user presses Alt+F4 or clicks the X.
    if (e.type == SDL_QUIT) {
        return request_quit();
    }

    if(e.type == SDL_WINDOWEVENT) {
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST && _scriptHost) _scriptHost->input().focus_lost();
        if(e.window.event == SDL_WINDOWEVENT_MINIMIZED){
            stop_rendering = true;
        }
        if(e.window.event == SDL_WINDOWEVENT_RESTORED) {
            stop_rendering = false;
        }
        if(e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
           e.window.event == SDL_WINDOWEVENT_RESIZED) {
            resize_requested = true;
        }
    }
    // Let ImGui observe every event before deciding whether the
    // editor camera should consume it.
    ImGui_ImplSDL2_ProcessEvent(&e);

    if(e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
        // Esc in Play goes back to the editor instead of closing the engine. Scripted test runs
        // keep the old behaviour below: Esc is forwarded to scripts and quits.
        // OS key repeat of a held Esc must not fall through to the editor-mode quit below.
        if (!automated_run_environment() && e.key.repeat) return false;
        if (!automated_run_environment() && !_editorMode) {
            // Scripts still see Escape, as in automated runs, before we leave Play.
            if (_scriptHost && _mouseCaptured && !ImGui::GetIO().WantCaptureKeyboard)
                _scriptHost->input().event(mirabilis::scripting::Key::Escape,true,false);
            set_editor_mode(true);
            return false;
        }
        // A popup (such as the unsaved-changes prompt) takes Esc as "close me".
        if (!automated_run_environment() &&
            ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            return false;
        }
        if (!automated_run_environment()) {
            return request_quit();
        }
        if (!_editorMode && _scriptHost && _mouseCaptured && !ImGui::GetIO().WantCaptureKeyboard)
            _scriptHost->input().event(mirabilis::scripting::Key::Escape,true,e.key.repeat != 0);
        return true;
    }

    // Hotkeys below must not fire while a text field has the keyboard.
    const bool typingInTextField = ImGui::GetIO().WantTextInput;

    if (e.type == SDL_KEYDOWN &&
        e.key.keysym.sym == SDLK_TAB &&
        e.key.repeat == 0 &&
        !typingInTextField) {
        set_editor_mode(!_editorMode);
    }

    // F9 prints the current view as a MIRABILIS_TEST_CAMERA string.  A bug
    // that only appears from one viewpoint cannot be measured until a
    // headless capture can stand exactly where the eye that found it stood,
    // and reading five numbers back off the screen is how they get there.
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_F9 &&
        e.key.repeat == 0) {
        const Camera& view = _editorMode ? _editorCamera : mainCamera;
        fmt::print(
            "MIRABILIS_TEST_CAMERA='{:.3f} {:.3f} {:.3f} {:.3f} {:.3f}'\n",
            view.position.x, view.position.y, view.position.z,
            view.pitch, view.yaw);
        fmt::print("Portal state: scene={} noClip={} offscreen={} recursion={}\n",
            _sceneDocument.activeFilename, _noClip.enabled,
            _portalCameras.useOffscreen, _portalRender.recursionEnabled);
        const auto printPortal = [](const char* name, const Portal& p) {
            fmt::print("{} placed={} position={},{},{} normal={},{},{} half={}/{} host={}\n",
                name, p.placed, p.position.x, p.position.y, p.position.z,
                p.normal.x, p.normal.y, p.normal.z, p.halfWidth, p.halfHeight, p.hostWallObject.value_or(InvalidSceneObject));
        };
        printPortal("Blue", _bluePortal);
        printPortal("Orange", _orangePortal);
        const char* recording = SDL_getenv("MIRABILIS_PORTAL_RECORD");
        const bool stop = recording && recording[0] == '1';
        SDL_setenv("MIRABILIS_PORTAL_RECORD", stop ? "0" : "1", 1);
        if (!stop) {
            std::error_code error;
            std::filesystem::create_directories("../../tmp/portal-live", error);
            std::ofstream state("../../tmp/portal-live/state.txt");
            state << fmt::format("Scene={} noClip={} offscreen={} recursion={}\nCamera={},{},{} pitch={} yaw={}\n",
                _sceneDocument.activeFilename, _noClip.enabled, _portalCameras.useOffscreen,
                _portalRender.recursionEnabled, view.position.x, view.position.y, view.position.z, view.pitch, view.yaw);
            const auto save = [&](const char* name, const Portal& p) {
                state << fmt::format("{} placed={} position={},{},{} normal={},{},{} half={}/{} host={}\n",
                    name, p.placed, p.position.x, p.position.y, p.position.z,
                    p.normal.x, p.normal.y, p.normal.z, p.halfWidth, p.halfHeight, p.hostWallObject.value_or(InvalidSceneObject));
            };
            save("Blue", _bluePortal); save("Orange", _orangePortal);
            state << fmt::format("renderer={} debugView={} renderScale={} tonemap={} exposure={} autoExposure={} fxaa={}\n",
                int(_rendererMode), int(_debugViews.view), renderScale, _postProcess.tonemapEnabled,
                _postProcess.tonemapExposure, _autoExposure.enabled, _postProcess.fxaaEnabled);
            for (const auto& pair : _authoredPortals.pairs) {save("Authored A", pair.first); save("Authored B", pair.second);}
            write_capture_lighting(state);
            if (!state || error) SDL_setenv("MIRABILIS_PORTAL_RECORD", "0", 1);
        }
        const char* active = SDL_getenv("MIRABILIS_PORTAL_RECORD");
        fmt::print("Portal recording {}: ../../tmp/portal-live (F9 toggles; auto-stops after 600 frames)\n",
            stop ? "stopped" : (active && active[0] == '1' ? "started" : "failed to start"));
    }

    // Handle this before the gameplay WASD code below.  Without
    // consuming the event, the S in Ctrl+S also starts backward
    // movement for one frame (or while the key is held).
    if (e.type == SDL_KEYDOWN &&
        e.key.keysym.sym == SDLK_s &&
        (e.key.keysym.mod & KMOD_CTRL) != 0 &&
        e.key.repeat == 0 &&
        !ImGui::GetIO().WantTextInput) {
        save_editor_scene();
        _playerInput.backward = false;
        return false;
    }

    if (!_editorMode && _scriptHost && (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)) {
        if (const auto key = script_key(e.key.keysym.sym)) {
            const bool down = e.type == SDL_KEYDOWN;
            const bool modifierHeld = !down && ((*key == mirabilis::scripting::Key::Control && (e.key.keysym.mod & KMOD_CTRL)) ||
                (*key == mirabilis::scripting::Key::Shift && (e.key.keysym.mod & KMOD_SHIFT)));
            if (!modifierHeld && (!down || (_mouseCaptured && !ImGui::GetIO().WantCaptureKeyboard)))
                _scriptHost->input().event(*key,down,e.key.repeat != 0);
        }
    }

    if (!_editorMode &&
        e.type == SDL_KEYDOWN &&
        e.key.keysym.sym == SDLK_r &&
        e.key.repeat == 0 &&
        !typingInTextField) {
        retract_portals();
    }

    if (!_editorMode && e.type == SDL_KEYDOWN && e.key.repeat == 0 && !typingInTextField) {
        if (e.key.keysym.sym == SDLK_F1) {
            respawn_player();
        } else if (e.key.keysym.sym == SDLK_F2) {
            _noClip.enabled = !_noClip.enabled;
            _noClip.up = false;
            _noClip.down = false;
            _playerMovement.velocity = glm::vec3(0.0f);
        }
    }
    // Relative mouse mode hides and locks the cursor, so the Play Controls
    // panel (No Clip Speed among its sliders) is otherwise undraggable while
    // playing. Holding Alt frees the cursor for it without leaving play mode
    // or, unlike Tab, disabling no clip. Movement input is already gated on
    // _mouseCaptured elsewhere, so it naturally pauses while this is held.
    if (!_editorMode && e.type == SDL_KEYDOWN &&
        e.key.keysym.sym == SDLK_LALT && e.key.repeat == 0) {
        set_mouse_capture(false);
    }
    if (!_editorMode && e.type == SDL_KEYUP &&
        e.key.keysym.sym == SDLK_LALT) {
        set_mouse_capture(true);
    }

    if (_editorMode) {
        // Match the conventional ImGuizmo/Unity-style transform
        // bindings, but leave W/A/S/D to the fly camera while
        // RMB is held.
        if (e.type == SDL_KEYDOWN && e.key.repeat == 0 &&
            !_editorCameraLooking &&
            !ImGui::GetIO().WantCaptureKeyboard) {
            if (e.key.keysym.sym == SDLK_w) {
                _editorGizmo.operation = EditorGizmoOperation::Translate;
            } else if (e.key.keysym.sym == SDLK_e) {
                _editorGizmo.operation = EditorGizmoOperation::Rotate;
            } else if (e.key.keysym.sym == SDLK_r) {
                _editorGizmo.operation = EditorGizmoOperation::Scale;
            } else if (e.key.keysym.sym == SDLK_s) {
                _editorGizmo.snapping = !_editorGizmo.snapping;
            }
        }
        if (e.type == SDL_KEYDOWN &&
            e.key.keysym.sym == SDLK_d &&
            (e.key.keysym.mod & KMOD_CTRL) != 0 &&
            e.key.repeat == 0 &&
            !ImGui::GetIO().WantCaptureKeyboard) {
            duplicate_selected_scene_object();
        }
        if (e.type == SDL_KEYDOWN &&
            e.key.keysym.sym == SDLK_DELETE &&
            e.key.repeat == 0 &&
            !ImGui::GetIO().WantCaptureKeyboard) {
            delete_selected_scene_object();
        }

        // The cursor remains free for ImGui. Hold RMB over the
        // scene to temporarily capture it for fly-camera input.
        if (e.type == SDL_MOUSEBUTTONDOWN &&
            e.button.button == SDL_BUTTON_RIGHT &&
            !ImGui::GetIO().WantCaptureMouse) {
            _editorCameraLooking = true;
            set_mouse_capture(true);
        }
        if (e.type == SDL_MOUSEBUTTONUP &&
            e.button.button == SDL_BUTTON_RIGHT &&
            _editorCameraLooking) {
            _editorCameraLooking = false;
            _editorCamera.velocity = glm::vec3(0.0f);
            set_mouse_capture(false);
        }
        if (_editorCameraLooking &&
            (e.type == SDL_MOUSEMOTION ||
             e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)) {
            _editorCamera.processSDLEvent(e);
        }
        if (e.type == SDL_MOUSEBUTTONDOWN &&
            e.button.button == SDL_BUTTON_LEFT &&
            !ImGui::GetIO().WantCaptureMouse &&
            !ImGuizmo::IsOver()) {
            select_scene_object_at_screen_position(
                e.button.x, e.button.y);
        }
    } else {
        if (_mouseCaptured && e.type == SDL_MOUSEMOTION) {
            mainCamera.processSDLEvent(e);
        }

        if (_mouseCaptured && e.type == SDL_KEYDOWN) {
            if (e.key.keysym.sym == SDLK_w) _playerInput.forward = true;
            if (e.key.keysym.sym == SDLK_s) _playerInput.backward = true;
            if (e.key.keysym.sym == SDLK_a) _playerInput.left = true;
            if (e.key.keysym.sym == SDLK_d) _playerInput.right = true;
            if (e.key.keysym.sym == SDLK_SPACE) {
                if (_noClip.enabled) _noClip.up = true;
                else if (e.key.repeat == 0) _playerInput.jumpPressed = true;
            }
            if (_noClip.enabled && (e.key.keysym.sym == SDLK_LCTRL ||
                                e.key.keysym.sym == SDLK_RCTRL)) {
                _noClip.down = true;
            }
        }

        if (_mouseCaptured && e.type == SDL_MOUSEWHEEL) {
            int wheelY = e.wheel.y;
            if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                wheelY = -wheelY;
            }
            if (wheelY < 0) {
                _playerInput.jumpPressed = true;
            }
        }

        if (_mouseCaptured && e.type == SDL_MOUSEBUTTONDOWN &&
            e.button.button == SDL_BUTTON_LEFT) {
            place_portal(_bluePortal, _orangePortal);
        }
        if (_mouseCaptured && e.type == SDL_MOUSEBUTTONDOWN &&
            e.button.button == SDL_BUTTON_RIGHT) {
            place_portal(_orangePortal, _bluePortal);
        }
        if (_mouseCaptured && e.type == SDL_KEYUP) {
            if (e.key.keysym.sym == SDLK_w) _playerInput.forward = false;
            if (e.key.keysym.sym == SDLK_s) _playerInput.backward = false;
            if (e.key.keysym.sym == SDLK_a) _playerInput.left = false;
            if (e.key.keysym.sym == SDLK_d) _playerInput.right = false;
            if (e.key.keysym.sym == SDLK_SPACE) _noClip.up = false;
            if (e.key.keysym.sym == SDLK_LCTRL ||
                e.key.keysym.sym == SDLK_RCTRL) _noClip.down = false;
        }
    }

    return false;
}
