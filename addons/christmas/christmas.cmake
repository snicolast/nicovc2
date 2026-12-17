# The seasonal branch includes this at configure time. The standalone
# build can also load it via CMAKE_PROJECT_VirtuaCop2Native_INCLUDE.
include_guard(GLOBAL)
function(vc2_christmas_build)
    set(addon "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    # Generate only private translation units. Reject ambiguous source
    # matches rather than silently patching the wrong rendering pass.
    function(xmas_replace var anchor replacement)
        string(FIND "${${var}}" "${anchor}" pos)
        string(FIND "${${var}}" "${anchor}" tail REVERSE)
        if(pos LESS 0 OR NOT pos EQUAL tail)
            message(FATAL_ERROR "Christmas add-on: check integration point ${anchor}")
        endif()
        string(REPLACE "${anchor}" "${replacement}" patched "${${var}}")
        set(${var} "${patched}" PARENT_SCOPE)
    endfunction()
    set(unit "src/video/model2_video.cpp")
    set(path "${CMAKE_SOURCE_DIR}/${unit}")
    get_target_property(units machine SOURCES)
    if(NOT unit IN_LIST units)
        message(FATAL_ERROR "Christmas add-on: unrecognised VC2 machine target")
    endif()

    # The renderer has no callback here. Generate one private translation
    # unit for this build and reject a missing or ambiguous insertion point.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" source)
    set(anchor "m_motion->finish(m_raster->poly_list, m_raster->poly_list_index);")
    string(FIND "${source}" "${anchor}" at)
    string(FIND "${source}" "${anchor}" last REVERSE)
    if(at LESS 0 OR NOT at EQUAL last)
        message(FATAL_ERROR "Christmas add-on: check VC2's end-of-motion integration point")
    endif()
    # In this VC2 revision m_steady_light is set for PC Edition only
    # (!fe.settings.running && !check.on in SdlFront::game_options).
    set(call "if (m_scene_listed && m_steady_light && christmas::session.mode==christmas::Session::Arcade)
      christmas::StreetDecor::prepare(m_gpu_faces,m_gpu_looks);
    if (m_scene_listed && m_steady_light && christmas::active(m_workram))
    {
        static thread_local christmas::Holiday holiday;
        static thread_local christmas::Snow snow;
        auto track = [&](uint64_t key, const scene::Instance &hat, const float *box, uint32_t count) {
            m_motion->begin_object(key, key, true, hat.matrix, poly_vertex(hat.focus[0], hat.focus[1]));
            return christmas::track_flight(*m_motion, box, count);
          };
        christmas::Guests::prepare(m_gpu_faces, m_gpu_looks, [&](const auto &in) {
          SceneMore part{};
          scene_faces_for(in, part);
          return part;
        });
        holiday.frame(m_workram, m_extra_list, m_scene, m_scene_more, m_gpu_faces, m_gpu_looks, track);
        if (christmas::session.mode==christmas::Session::FileOne) snow.draw(m_workram, m_extra_list, m_wide, m_scene, m_scene_more, m_gpu_faces, m_gpu_looks, track);
    }")
    set(marker "const bool lamps = m_sun_shadows && m_sun_share < LAMPS_BELOW && m_cam.ok;")
    xmas_replace(source "${marker}" "if (christmas::dance.active) christmas::dance.bind(m_workram, m_scene, m_wide);
  ${marker}")
    set(marker "if (!in.in_rom()) { out.left_out++; continue; }")
    xmas_replace(source "${marker}" "${marker}
      if ((christmas::dance.active || christmas::rush.active()) && int(in.window) != scene_window) continue;")
    set(marker "g.matrix[3][3] = normal_scale;")
    xmas_replace(source "${marker}" "${marker}
    if (christmas::dance.active) christmas::dance.apply(i, in, g.matrix);")
    set(marker "out.gone_from = out.instances.size();")
    xmas_replace(source "${marker}" "christmas::StreetDecor::arrival(models,m_gpu_looks,out,scene_window,wide);
  if (christmas::dance.active || christmas::rush.active())
    christmas::Guests::draw(christmas::dance, m_scene, m_gpu_looks, out, scene_window, wide);
  ${marker}")
    string(REPLACE "${anchor}" "${call}\n\t${anchor}" source "${source}")
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/christmas_video.cpp")
    file(CONFIGURE OUTPUT "${generated}" CONTENT "#include \"snow.h\"\n#include \"guests.h\"\n@source@" @ONLY)
    list(REMOVE_ITEM units "${unit}")
    set_property(TARGET machine PROPERTY SOURCES "${units};${generated}")
    set_source_files_properties("${generated}" PROPERTIES INCLUDE_DIRECTORIES "${addon};${CMAKE_SOURCE_DIR}/src/scene")
    if(CMAKE_PROJECT_VirtuaCop2Native_INCLUDE MATCHES "christmas[.]cmake$")
        set_target_properties(VirtuaCop2 PROPERTIES OUTPUT_NAME "VirtuaCop2-Christmas")
    endif()
    # Draw the optional collectible game in the HUD, before the sights.
    # Replace the music bus only. The sound board continues to run its
    # usual timeline and effects. PC edition in File 1 only.
    set(host "src/runtime/main_game.cpp")
    set(host_path "${CMAKE_SOURCE_DIR}/${host}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${host_path}")
    file(READ "${host_path}" main)
    xmas_replace(main "m.sound.music_gain = front.music_gain;" "m.sound.music_gain =
      front.win.use_gpu && front.scene_test >= SdlFront::SCENE_NEW && !front.fe.settings.running &&
      !front.check.on && (christmas::session.mode == christmas::Session::Arcade ||
      christmas::active(bus_ram(Ram::Work).data())) ? 0.f : front.music_gain;")
    set(host_generated "${CMAKE_CURRENT_BINARY_DIR}/christmas_main.cpp")
    file(CONFIGURE OUTPUT "${host_generated}" CONTENT "#include \"hat.h\"\n@main@" @ONLY)
    set(front "src/runtime/sdl_front.cpp")
    set(front_path "${CMAKE_SOURCE_DIR}/${front}")
    get_target_property(window_units VirtuaCop2 SOURCES)
    if(NOT front IN_LIST window_units OR NOT host IN_LIST window_units)
        message(FATAL_ERROR "Christmas add-on: unrecognised SDL host")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${front_path}")
    file(READ "${front_path}" window)
    # Keep the existing menu, input bindings, animations and PLAY credit.
    # The second PLAY variant uses its own hint and starts a separate session.
    set(ui "src/ui/frontend.cpp")
    if(NOT ui IN_LIST window_units)
        message(FATAL_ERROR "Christmas add-on: unrecognised front end")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${ui}")
    file(READ "${CMAKE_SOURCE_DIR}/${ui}" frontend)
    # PLAY opens a second list in the same side menu. Both modes share
    # the normal credit action and leave DEBUG and the pause menu alone.
    xmas_replace(frontend [=[        if (show_debug) list.insert(list.begin() + 1,]=]
        [=[        const auto &season = christmas::session;
        if (season.play_menu)
            return {{PLAY, L"VIRTUA COP 2", L"", list.front().hint},
                    {PLAY, L"CHRISTMAS RUSH", L"",
                     season.supported ? L"60 seconds. Shoot Santa for gifts and extra time!"
                                      : L"Requires Vulkan and the new 3D renderer",
                     season.supported, christmas::Session::rush_row},
                    {BACK, L"BACK", L"", L"Return to the main menu"}};
        if (!season.disabled) list.front().hint = L"Choose a game mode";
        if (show_debug) list.insert(list.begin() + 1,]=])
    xmas_replace(frontend "case PLAY: push(Action::Play); break;" [=[case PLAY:
        if (!christmas::session.disabled && !christmas::session.play_menu) {
            open(Screen::Main);
            christmas::session.play_menu = true;
            slide_from_ = now_seconds();
            slide_intro_ = false;
            break;
        }
        christmas::session.select(it.index);
        push(Action::Play);
        break;]=])
    xmas_replace(frontend "case Screen::Main: selected_ = index_of(QUIT); dirty_ = true; break;"
        [=[case Screen::Main:
        if (christmas::session.play_menu) {
            christmas::session.play_menu = false;
            open(Screen::Main);
            slide_from_ = now_seconds();
            slide_intro_ = false;
        } else { selected_ = index_of(QUIT); dirty_ = true; }
        break;]=])
    xmas_replace(frontend "return list[i].id == PLAY ||" "return (list[i].id == PLAY && !christmas::session.play_menu) ||")
    xmas_replace(frontend "if (screen_ != Screen::Main) keys.push_back(" "if (screen_ != Screen::Main || christmas::session.play_menu) keys.push_back(")
    xmas_replace(frontend "if (screen_ == Screen::Pause || screen_ == Screen::Debug) {"
        [=[if (christmas::session.play_menu) {
        text(TITLE, U(64), L"PLAY", tx, y0 - U(6), 2, {GOLD_TOP, GOLD_BOTTOM, EDGE, U(3), 1, U(4)});
        y0 += U(84);
    } else if (screen_ == Screen::Pause || screen_ == Screen::Debug) {]=])
    set(marker "                         : debug_row(it.id)  ?")
    xmas_replace(frontend "${marker}" "                         : it.id == PLAY && it.index == christmas::Session::rush_row
                                             ? Style{0xE3FFF5, 0x55ECA1, EDGE, U(2), 1, U(3)}
${marker}")
    set(marker "        int tw = text(TITLE, px, it.label, ix, ty, 2, st);")
    xmas_replace(frontend "${marker}" "${marker}
        if (it.id == PLAY && it.index == christmas::Session::rush_row) {
            const int h_tree = std::max(21, sp * 4 / 5), w_tree = h_tree * 17 / 21;
            tw += w_tree + U(14);
            const int x0 = ix - tw, y0 = y + (sp - h_tree) / 2;
            christmas::tree([&](int x, int j, uint32_t rgb) {
                fill(x0 + x*w_tree/17, y0 + j*h_tree/21,
                     x0 + (x+1)*w_tree/17, y0 + (j+1)*h_tree/21, rgb, it.enabled ? 1.f : 0.4f);
            });
        }")
    set(ui_generated "${CMAKE_CURRENT_BINARY_DIR}/christmas_menu.cpp")
    file(CONFIGURE OUTPUT "${ui_generated}" CONTENT "#include \"session.h\"\n#include \"tree.h\"\n@frontend@" @ONLY)
    set_source_files_properties("${ui_generated}" PROPERTIES INCLUDE_DIRECTORIES "${addon};${CMAKE_SOURCE_DIR}/src/ui")
    list(REMOVE_ITEM window_units "${ui}")
    list(APPEND window_units "${ui_generated}")

    set(marker "  fe.gpu = win.use_gpu;")
    xmas_replace(window "${marker}" "${marker}
  christmas::session.configure(menu, std::getenv(\"VC2_CHRISTMAS\"), std::getenv(\"VC2_XMAS_ARCADE\"));")
    set(marker "  win.gun_border = win.vk.gun_border =")
    xmas_replace(window "${marker}" "  christmas::session.supported = win.use_gpu && scene_test >= SCENE_NEW && !check.on && !replaying;
${marker}")
    xmas_replace(window "      fe.loading_hint.clear();" "      if (christmas::session.mode == christmas::Session::Arcade)
      {
        debug_jump::start({0,0,0}, false, true);
        fe.loading_hint = L\"CHRISTMAS RUSH\";
      }
      else fe.loading_hint.clear();")
    xmas_replace(window "  quit = restart = false;" "  quit = restart = false;
  christmas::session.select(0);
  christmas::visible = false;
  christmas::bonus = {};
  christmas::rush = {};
  christmas::dance = {};")
    xmas_replace(window "e.key.key == SDLK_F7 && fe.show_debug && win.use_gpu"
        "e.key.key == SDLK_F7 && fe.show_debug && win.use_gpu && christmas::session.mode == christmas::Session::Normal")
    # Supersample the 3D scene in small windows. Honour explicit overrides.
    set(marker "  vk.hud_on = p.hud_on;")
    xmas_replace(window "${marker}" "  christmas::StreetDecor::stage(t);
${marker}")
    set(marker "  p.wide = win.wide();")
    xmas_replace(window "${marker}" "  christmas::StreetDecor::intro_time=-1.f;
  if (christmas::session.arriving())
  {
    const int frame=christmas::session.intro_frames;
    christmas::rush.snow_offset=frame;
    christmas::StreetDecor::intro_time=audio ?
        christmas::bonus.music.audible(SDL_GetAudioStreamQueued(audio)/4) : float(frame)/christmas::Rush::hz;
  }
  if ((christmas::rush.active() || christmas::session.arriving()) && !scale_3d) p.want=std::max(p.want,3);
${marker}")
    # Only the car arrival runs in real time. Stage selection and the
    # FILE card stay behind the loading backdrop even with Motion Smooth.
    xmas_replace(window "return !menu ? -1 : fe.backdrop()" "return !menu || christmas::session.arriving() ? -1 : fe.backdrop()")
    xmas_replace(window "return !fe.active() && launching();" "return !christmas::session.arriving() && !fe.active() && launching();")
    xmas_replace(window "if (debug_jump::busy()) return !fe.active();" "if (debug_jump::busy()) return !christmas::session.arriving() && !fe.active();")
    xmas_replace(window "v.no_flash = !fe.settings.cur().shot_flash;" "v.no_flash = christmas::session.arriving() || !fe.settings.cur().shot_flash;")
    set(input_marker "  inputs(b);")
    set(hud_marker "    if (sights && hud_ref_ok) hud_before = hud;")
    set(audio_marker "    chime.mix(samples);")
    xmas_replace(window "${input_marker}" "${input_marker}
  auto &season = christmas::session;
  if (menu && season.mode == christmas::Session::Arcade)
  {
    season.intro(debug_jump::busy(), vc2::state(), mem_read(vc2::STAGE,4));
    if (season.arriving())
      christmas::StreetDecor::capture(christmas::Camera(bus_ram(Ram::Work).data()),season.intro_frames==3);
    if (debug_jump::busy())
    {
      // Only the automatic stage selection may fire during the transition.
      b.in1 |= Model2Board::TRIGGER1 | Model2Board::TRIGGER2;
      guns.hold_fire = true;
    }
  }
  if (!season.arriving()) christmas::bonus_frame(b, guns, win.use_gpu && scene_test >= SCENE_NEW &&
      !fe.settings.running && !check.on && !fe.active() && !debug_jump::busy() && !replaying,
      win.wide(), bus_ram(Ram::Work).data(), uint32_t(SDL_GetPerformanceCounter()));
  #include \"rush.inl\"
  #include \"interlude.inl\"")
    xmas_replace(window "const bool sights = fe.settings.crosshair && !fe.active();\n  /* players" "const bool sights = fe.settings.crosshair && !fe.active() && !christmas::dance.active && !christmas::session.arriving() && christmas::rush.mode!=christmas::Rush::Farewell;\n  /* players")
    xmas_replace(window "${hud_marker}" "    if (christmas::session.arriving())
    {
      std::fill(hud.begin(), hud.end(), 0u);
      if (hud_ref_ok) std::fill(hud_ref.begin(), hud_ref.end(), 0u);
      christmas::snowfall({hud.data()+wide_hud::MARGIN,
          hud_ref_ok ? hud_ref.data()+wide_hud::MARGIN : nullptr, wide_hud::WIDTH, win.wide()},
          christmas::session.intro_frames);
    }
    else if (christmas::visible)
    {
      const christmas::Canvas canvas{hud.data()+wide_hud::MARGIN,
        hud_ref_ok ? hud_ref.data()+wide_hud::MARGIN : nullptr, wide_hud::WIDTH, win.wide()};
      const auto &s = christmas::bonus;
      if (christmas::dance.active || christmas::rush.active())
      {
        std::fill(hud.begin(), hud.end(), 0u);
        if (hud_ref_ok) std::fill(hud_ref.begin(), hud_ref.end(), 0u);
        if (christmas::rush.active()) christmas::rush_hud(canvas, s);
        else christmas::showtime(canvas, christmas::dance, s.from_x, s.from_y);
      }
      else s.draw(canvas);
    }
${hud_marker}")
    xmas_replace(window "${audio_marker}" "    if (christmas::visible || christmas::session.arriving()) {
      christmas::bonus.music.mix(samples, 0.25f * gain * music_gain);
      christmas::bonus.sounds.mix(samples, 0.25f * gain * fx_gain);
    }
${audio_marker}")
    # Show the card on an intentional exit, never on a window close,
    # cancelled loading screen, renderer failure or an ordinary VC2 game.
    xmas_replace(window "case Frontend::Action::Quit: quit = true; break;"
        "case Frontend::Action::Quit: christmas::rush.sign_off = christmas::rush.active(); quit = true; break;")
    xmas_replace(window "case Frontend::Action::QuitToMenu: case Frontend::Action::Restart:"
        "case Frontend::Action::QuitToMenu:
      christmas::rush.sign_off = christmas::rush.active();
      [[fallthrough]];
    case Frontend::Action::Restart:")
    set(marker "    if (e.type == SDL_EVENT_QUIT) quit = true;")
    xmas_replace(window "${marker}" "${marker}
    if (christmas::rush.mode==christmas::Rush::Farewell)
    {
      if (e.type==SDL_EVENT_QUIT) { restart=false; christmas::rush.sign_off=false; }
      // Keep window and device events alive, but never skip the card.
      if (e.type==SDL_EVENT_KEY_DOWN || e.type==SDL_EVENT_MOUSE_BUTTON_DOWN ||
          e.type==SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type==SDL_EVENT_JOYSTICK_BUTTON_DOWN) continue;
    }
    if (christmas::rush.active() && !fe.active() && e.type==SDL_EVENT_KEY_DOWN && !e.key.repeat)
    {
      auto &game=christmas::rush;
      const auto key=e.key.key;
      if (!menu && key==SDLK_ESCAPE) game.sign_off=true;
      if (key==SDLK_RETURN || key==SDLK_KP_ENTER) game.enter(christmas::bonus,win.wide());
      else if (game.mode==christmas::Rush::Ranking)
      {
        if (key==SDLK_LEFT) game.choice=christmas::Rush::Retry;
        if (key==SDLK_RIGHT) game.choice=christmas::Rush::Exit;
      }
      else if (game.mode==christmas::Rush::Initials)
      {
        if (key>=SDLK_A && key<=SDLK_Z) game.letter(char('A'+key-SDLK_A));
        if (key==SDLK_LEFT || key==SDLK_BACKSPACE) game.cursor=(game.cursor+2)%3;
        if (key==SDLK_RIGHT) game.cursor=(game.cursor+1)%3;
        if (key==SDLK_UP || key==SDLK_DOWN) game.cycle(game.cursor,key==SDLK_UP ? 1 : -1);
      }
    }")
    set(front_generated "${CMAKE_CURRENT_BINARY_DIR}/christmas_front.cpp")
    file(CONFIGURE OUTPUT "${front_generated}" CONTENT "#include \"rush_hud.h\"\n#include \"street_decor.h\"\n#include \"../audio/sound_host.h\"\n@window@" @ONLY)
    # Extend only the holiday copy of the final compositing pass. Draw at
    # output resolution, under the HUD, with no full-window CPU upload.
    set(vk "src/video/vk_renderer.cpp")
    set(join_path "${SHADER_DIR}/join.frag")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/${vk}" "${join_path}" "${addon}/rush.glsl")
    file(READ "${join_path}" join)
    file(READ "${addon}/rush.glsl" effects)
    xmas_replace(join "float sky_zoom; } u;" "float sky_zoom;
    float rushTime; float rushHit; uvec2 rings[5]; vec2 shot; } u;")
    xmas_replace(join "void main()" "${effects}\nvoid main()")
    set(marker "vec4 f = u.hud_k > 0.0 ? front_hd")
    xmas_replace(join "${marker}" "if (u.rushTime >= 0.0) c = rushPicture(c);
  vec4 f = u.hud_k < 0.0 ? rushHud(vec2(side, f_uv.y)) :
           u.hud_k > 0.0 ? front_hd")
    set(frag "${CMAKE_CURRENT_BINARY_DIR}/christmas_join.frag")
    file(CONFIGURE OUTPUT "${frag}" CONTENT "@join@" @ONLY)
    add_custom_command(OUTPUT "${frag}.h"
        COMMAND ${GLSLANG} -V --target-env vulkan1.3 --vn spv_join_frag -o "${frag}.h" "${frag}"
        DEPENDS "${frag}" ${GLSLANG_TARGET} VERBATIM)
    file(READ "${CMAKE_SOURCE_DIR}/${vk}" renderer)
    xmas_replace(renderer "#include \"join.frag.h\"" "#include \"christmas_join.frag.h\"")
    xmas_replace(renderer "const float look[18] =" "float look[32] =")
    xmas_replace(renderer "use(JOIN, look, sizeof look);"
        "christmas::rush_view(christmas::rush, look);
    use(JOIN, look, sizeof look);")
    set(vk_generated "${CMAKE_CURRENT_BINARY_DIR}/christmas_vk.cpp")
    file(CONFIGURE OUTPUT "${vk_generated}" CONTENT "#include \"rush_view.h\"\n@renderer@" @ONLY)
    set_source_files_properties("${vk_generated}" PROPERTIES INCLUDE_DIRECTORIES "${addon};${CMAKE_SOURCE_DIR}/src/video;${CMAKE_SOURCE_DIR}/src/scene")
    list(REMOVE_ITEM window_units "${vk}")
    list(APPEND window_units "${vk_generated}" "${frag}.h")
    list(REMOVE_ITEM window_units "${front}" "${host}")
    set_property(TARGET VirtuaCop2 PROPERTY SOURCES "${window_units};${front_generated};${host_generated}")
    set_source_files_properties("${front_generated}" "${host_generated}" PROPERTIES INCLUDE_DIRECTORIES "${addon};${CMAKE_SOURCE_DIR}/src/runtime;${CMAKE_SOURCE_DIR}/src/scene")

    if(VC2_TESTS)
        add_executable(christmas_test "${addon}/hat_test.cpp" src/scene/motion.cpp)
        target_include_directories(christmas_test PRIVATE src/scene src/runtime)
        add_test(NAME christmas_hat COMMAND christmas_test)
        set_tests_properties(christmas_hat PROPERTIES ENVIRONMENT "VC2_CHRISTMAS=1")
    endif()
endfunction()
cmake_language(DEFER CALL vc2_christmas_build)
