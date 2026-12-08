static FMPM_DSP_RAM_CODE post_real pipe_post(struct fmpm_dsp *v, float input, float auxiliary, float raw, uint32_t cursor)
{
    uint32_t word_0 = float_bits(input);
    uint32_t word_1 = float_bits(auxiliary);
    uint32_t word_7 = float_bits(raw);
    const post_real signal_10 = post_mul(v, post_parameter(v, 0x25), post_parameter(v, 0x4c));
    uint32_t word_11 = cursor;
    const post_real old_post_selected_input_12 = post_state(v, STATE_POST_SELECTED_INPUT);
    const post_real signal_14 = post_mul(v, signal_10, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cef0u), 4));
    const post_real coefficient_54_15 = post_parameter(v, 0x54);
    const post_real signal_17 = post_mul(v, old_post_selected_input_12, post_parameter(v, 0x11));
    const post_real coefficient_0d_18 = post_parameter(v, 0x0d);
    uint32_t word_19 = (uint32_t)(post_integer(v, signal_14, 4));
    const post_real signal_20 = (post_real)(signed32(word_19));
    uint32_t word_21 = (word_11 + word_19);
    const post_real signal_33 = post_sub(v, signal_14, signal_20);
    uint32_t word_34 = (word_21 & 0x7ff);
    uint32_t word_38 = (word_21 + 0x1);
    uint32_t word_50 = cursor & 2047;
    const post_real signal_61 = post_sub(v, post_fload(v, (DSP_PIPE_POST_DELAY + ((word_38 & 0x7ff) * 0x4)), 4),
                                    post_fload(v, (DSP_PIPE_POST_DELAY + (word_34 * 0x4)), 4));
    const post_real signal_63 = post_sub(v, signal_17, post_state(v, STATE_ENHANCER_LOWPASS));
    const post_real signal_64 = post_mul(v, signal_61, signal_33);
    const post_real signal_67 = post_mul(v, post_state(v, STATE_POST_MAIN_INPUT), post_parameter(v, 0x56));
    const post_real signal_71 = post_add(v, signal_64, post_fload(v, (DSP_PIPE_POST_DELAY + (word_34 * 0x4)), 4));
    const post_real signal_73 = post_mul(v, signal_63, post_parameter(v, 0x0e));
    const post_real signal_75 = post_mul(v, coefficient_54_15, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    const post_real signal_77 = post_sub(v, signal_71, post_state(v, STATE_POST_DELAY_LOWPASS));
    const post_real signal_79 = post_add(v, signal_73, post_state(v, STATE_ENHANCER_LOWPASS));
    const post_real signal_81 = post_mul(v, coefficient_0d_18, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    const post_real signal_83 = post_mul(v, signal_77, post_parameter(v, 0x71));
    dsp_storeState(v, STATE_ENHANCER_LOWPASS, (uint32_t)(post_bits(v, signal_79, 4)), 4);
    uint32_t word_85 = (uint32_t)(dsp_stateBits(v, STATE_ENHANCER_LOWPASS));
    const int predicate_96 = !flushes(word_85);
    post_real signal_107;
    if (predicate_96) {
        signal_107 = signal_79;
    } else {
        const int predicate_97 = (word_85 == 0x0);
        post_real signal_103;
        if (predicate_97) {
            signal_103 = signal_79;
        } else {
            dsp_storeState(v, STATE_ENHANCER_LOWPASS, (uint32_t)(post_bits(v, signal_79, 4)), 4);
            const post_real state_9ce98_101 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
            dsp_storeState(v, STATE_ENHANCER_LOWPASS, 0x0, 4);
            signal_103 = state_9ce98_101;
        }
        signal_107 = signal_103;
    }
    const post_real signal_112 = post_sub(v, signal_17, signal_107);
    const post_real signal_114 = post_add(v, signal_83, post_state(v, STATE_POST_DELAY_LOWPASS));
    const post_real signal_115 = post_from_bits(v, word_1, 4);
    uint32_t word_116 = (uint32_t)(post_bits(v, signal_112, 4));
    const bool predicate_127 = within_unit(word_116);
    post_real signal_134;
    if (predicate_127) {
        signal_134 = signal_112;
    } else {
        const int predicate_129 = ((word_116 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_112, 4));
        post_real signal_133;
        if (predicate_129) {
            const post_real state_9cea8_131 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_133 = state_9cea8_131;
        } else {
            const post_real state_9ceac_132 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_133 = state_9ceac_132;
        }
        signal_134 = signal_133;
    }
    const post_real signal_139 = post_mul(v, signal_81, signal_134);
    dsp_storeState(v, STATE_POST_DELAY_LOWPASS, (uint32_t)(post_bits(v, signal_114, 4)), 4);
    uint32_t word_141 = (uint32_t)(dsp_stateBits(v, STATE_POST_DELAY_LOWPASS));
    const int predicate_152 = !flushes(word_141);
    post_real signal_163;
    if (predicate_152) {
        signal_163 = signal_114;
    } else {
        const int predicate_153 = (word_141 == 0x0);
        post_real signal_159;
        if (predicate_153) {
            signal_159 = signal_114;
        } else {
            dsp_storeState(v, STATE_POST_DELAY_LOWPASS, (uint32_t)(post_bits(v, signal_114, 4)), 4);
            const post_real state_9ce98_157 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
            dsp_storeState(v, STATE_POST_DELAY_LOWPASS, 0x0, 4);
            signal_159 = state_9ce98_157;
        }
        signal_163 = signal_159;
    }
    const post_real signal_168 = post_sub(v, signal_71, signal_163);
    uint32_t word_169 = (uint32_t)(post_bits(v, signal_139, 4));
    const bool predicate_180 = within_unit(word_169);
    post_real signal_187;
    if (predicate_180) {
        signal_187 = signal_139;
    } else {
        const int predicate_182 = ((word_169 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_139, 4));
        post_real signal_186;
        if (predicate_182) {
            const post_real state_9cea8_184 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_186 = state_9cea8_184;
        } else {
            const post_real state_9ceac_185 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_186 = state_9ceac_185;
        }
        signal_187 = signal_186;
    }
    const post_real signal_193 = post_mul(v, signal_187, post_parameter(v, 0x0c));
    uint32_t word_194 = (uint32_t)(post_bits(v, signal_168, 4));
    const bool predicate_205 = within_unit(word_194);
    post_real signal_212;
    if (predicate_205) {
        signal_212 = signal_168;
    } else {
        const int predicate_207 = ((word_194 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_168, 4));
        post_real signal_211;
        if (predicate_207) {
            const post_real state_9cea8_209 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_211 = state_9cea8_209;
        } else {
            const post_real state_9ceac_210 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_211 = state_9ceac_210;
        }
        signal_212 = signal_211;
    }
    const post_real signal_217 = post_mul(v, signal_75, signal_212);
    const post_real signal_219 = post_mul(v, signal_115, post_parameter(v, 0x76));
    uint32_t word_220 = (uint32_t)(post_bits(v, signal_217, 4));
    const bool predicate_231 = within_unit(word_220);
    post_real signal_238;
    if (predicate_231) {
        signal_238 = signal_217;
    } else {
        const int predicate_233 = ((word_220 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_217, 4));
        post_real signal_237;
        if (predicate_233) {
            const post_real state_9cea8_235 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_237 = state_9cea8_235;
        } else {
            const post_real state_9ceac_236 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_237 = state_9ceac_236;
        }
        signal_238 = signal_237;
    }
    const post_real signal_244 = post_mul(v, signal_238, post_parameter(v, 0x5c));
    dsp_store(v, (DSP_PIPE_POST_DELAY + (word_50 * 0x4)), (uint32_t)(post_bits(v, signal_219, 4)), 4);
    const post_real signal_249 = post_add(v, signal_244, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea0u), 4));
    dsp_storeState(v, STATE_POST_MAIN_INPUT, word_7, 4);
    dsp_storeState(v, STATE_POST_SELECTED_INPUT, word_0, 4);
    const post_real signal_252 = post_mul(v, signal_193, post_sub(v, signal_249, post_parameter(v, 0x5c)));
    uint32_t word_253 = (uint32_t)(post_bits(v, signal_252, 4));
    const bool predicate_264 = within_unit(word_253);
    post_real signal_271;
    if (predicate_264) {
        signal_271 = signal_252;
    } else {
        const int predicate_266 = ((word_253 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_252, 4));
        post_real signal_270;
        if (predicate_266) {
            const post_real state_9cea8_268 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_270 = state_9cea8_268;
        } else {
            const post_real state_9ceac_269 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_270 = state_9ceac_269;
        }
        signal_271 = signal_270;
    }
    uint32_t word_277 = (uint32_t)(post_bits(v, post_add(v, signal_67, signal_271), 4));
    const bool predicate_288 = within_unit(word_277);
    uint32_t word_295;
    if (predicate_288) {
        word_295 = word_277;
    } else {
        const int predicate_290 = ((word_277 & 0x80000000) != 0x0);
        uint32_t word_293;
        if (predicate_290) {
            uint32_t word_291 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_293 = word_291;
        } else {
            uint32_t word_292 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_293 = word_292;
        }
        word_295 = word_293;
    }
    const post_real signal_301 = post_mul(v, post_from_bits(v, word_295, 4), post_parameter(v, 0x4d));
    const post_real signal_304 = post_mul(v, post_state(v, STATE_ENHANCER_VELOCITY), post_parameter(v, 0x55));
    const post_real signal_307 = post_mul(v, post_state(v, STATE_ENHANCER_DISPLACEMENT), post_parameter(v, 0x51));
    const post_real signal_308 = post_sub(v, signal_301, signal_304);
    const post_real signal_311 = post_mul(v, post_from_bits(v, word_295, 4), post_parameter(v, 0x50));
    uint32_t word_312 = (uint32_t)(post_bits(v, signal_308, 4));
    const bool predicate_323 = within_unit(word_312);
    post_real signal_330;
    if (predicate_323) {
        signal_330 = signal_308;
    } else {
        const int predicate_325 = ((word_312 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_308, 4));
        post_real signal_329;
        if (predicate_325) {
            const post_real state_9cea8_327 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_329 = state_9cea8_327;
        } else {
            const post_real state_9ceac_328 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_329 = state_9ceac_328;
        }
        signal_330 = signal_329;
    }
    const post_real signal_336 = post_sub(v, signal_330, post_state(v, STATE_ENHANCER_DISPLACEMENT));
    const post_real signal_337 = post_add(v, signal_311, signal_307);
    uint32_t word_338 = (uint32_t)(post_bits(v, signal_336, 4));
    const bool predicate_349 = within_unit(word_338);
    post_real signal_358;
    uint32_t word_359;
    if (predicate_349) {
        signal_358 = signal_336;
        word_359 = word_338;
    } else {
        const int predicate_351 = ((word_338 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_336, 4));
        uint32_t word_355;
        if (predicate_351) {
            uint32_t word_353 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_355 = word_353;
        } else {
            uint32_t word_354 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_355 = word_354;
        }
        const post_real signal_356 = post_from_bits(v, word_355, 4);
        signal_358 = signal_356;
        word_359 = word_355;
    }
    const post_real signal_364 = post_mul(v, signal_358, post_parameter(v, 0x4e));
    const post_real signal_367 = post_mul(v, post_from_bits(v, word_359, 4), post_parameter(v, 0x52));
    const post_real signal_369 = post_add(v, signal_364, post_state(v, STATE_ENHANCER_VELOCITY));
    const post_real signal_370 = post_add(v, signal_337, signal_367);
    dsp_storeState(v, STATE_ENHANCER_VELOCITY, (uint32_t)(post_bits(v, signal_369, 4)), 4);
    uint32_t word_372 = (uint32_t)(dsp_stateBits(v, STATE_ENHANCER_VELOCITY));
    const bool predicate_383 = within_unit(word_372);
    post_real signal_414;
    if (predicate_383) {
        const int predicate_394 = !flushes(word_372);
        post_real signal_401;
        if (predicate_394) {
            signal_401 = signal_369;
        } else {
            const int predicate_395 = (word_372 == 0x0);
            post_real signal_400;
            if (predicate_395) {
                signal_400 = signal_369;
            } else {
                dsp_storeState(v, STATE_ENHANCER_VELOCITY, (uint32_t)(post_bits(v, signal_369, 4)), 4);
                const post_real state_9ce98_399 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                dsp_storeState(v, STATE_ENHANCER_VELOCITY, 0x0, 4);
                signal_400 = state_9ce98_399;
            }
            signal_401 = signal_400;
        }
        signal_414 = signal_401;
    } else {
        const int predicate_407 = ((word_372 & 0x80000000) != 0x0);
        dsp_storeState(v, STATE_ENHANCER_VELOCITY, (uint32_t)(post_bits(v, signal_369, 4)), 4);
        uint32_t word_411;
        if (predicate_407) {
            uint32_t word_409 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_411 = word_409;
        } else {
            uint32_t word_410 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_411 = word_410;
        }
        dsp_storeState(v, STATE_ENHANCER_VELOCITY, word_411, 4);
        const post_real old_enhancer_velocity_412 = post_state(v, STATE_ENHANCER_VELOCITY);
        signal_414 = old_enhancer_velocity_412;
    }
    const post_real signal_420 = post_mul(v, signal_414, post_parameter(v, 0x4e));
    const post_real signal_423 = post_mul(v, post_state(v, STATE_ENHANCER_VELOCITY), post_parameter(v, 0x4f));
    const post_real signal_425 = post_add(v, signal_420, post_state(v, STATE_ENHANCER_DISPLACEMENT));
    const post_real signal_426 = post_add(v, signal_370, signal_423);
    dsp_storeState(v, STATE_ENHANCER_DISPLACEMENT, (uint32_t)(post_bits(v, signal_425, 4)), 4);
    uint32_t word_428 = (uint32_t)(dsp_stateBits(v, STATE_ENHANCER_DISPLACEMENT));
    const bool predicate_439 = within_unit(word_428);
    post_real signal_470;
    if (predicate_439) {
        const int predicate_450 = !flushes(word_428);
        post_real signal_457;
        if (predicate_450) {
            signal_457 = signal_425;
        } else {
            const int predicate_451 = (word_428 == 0x0);
            post_real signal_456;
            if (predicate_451) {
                signal_456 = signal_425;
            } else {
                dsp_storeState(v, STATE_ENHANCER_DISPLACEMENT, (uint32_t)(post_bits(v, signal_425, 4)), 4);
                const post_real state_9ce98_455 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                dsp_storeState(v, STATE_ENHANCER_DISPLACEMENT, 0x0, 4);
                signal_456 = state_9ce98_455;
            }
            signal_457 = signal_456;
        }
        signal_470 = signal_457;
    } else {
        const int predicate_463 = ((word_428 & 0x80000000) != 0x0);
        dsp_storeState(v, STATE_ENHANCER_DISPLACEMENT, (uint32_t)(post_bits(v, signal_425, 4)), 4);
        uint32_t word_467;
        if (predicate_463) {
            uint32_t word_465 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_467 = word_465;
        } else {
            uint32_t word_466 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_467 = word_466;
        }
        dsp_storeState(v, STATE_ENHANCER_DISPLACEMENT, word_467, 4);
        const post_real old_enhancer_displacement_468 = post_state(v, STATE_ENHANCER_DISPLACEMENT);
        signal_470 = old_enhancer_displacement_468;
    }
    uint32_t word_478 =
        (uint32_t)(post_bits(v, post_add(v, signal_426, post_mul(v, signal_470, post_parameter(v, 0x53))), 4));
    const bool predicate_489 = within_unit(word_478);
    uint32_t word_496;
    if (predicate_489) {
        word_496 = word_478;
    } else {
        const int predicate_491 = ((word_478 & 0x80000000) != 0x0);
        uint32_t word_494;
        if (predicate_491) {
            uint32_t word_492 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_494 = word_492;
        } else {
            uint32_t word_493 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_494 = word_493;
        }
        word_496 = word_494;
    }
    const post_real signal_502 = post_mul(v, post_state(v, STATE_ENHANCER_PREVIOUS_OUTPUT), post_parameter(v, 0x66));
    const post_real signal_505 = post_mul(v, post_state(v, STATE_EQ_SECTION_2_HISTORY_2), post_fload(v, 0xc0093d00, 4));
    const post_real signal_508 = post_mul(v, post_state(v, STATE_EQ_SECTION_2_HISTORY_1), post_fload(v, 0xc0093cfc, 4));
    const post_real signal_510 = post_mul(v, signal_502, post_parameter(v, 0x9a));
    const post_real signal_513 = post_mul(v, post_state(v, STATE_EQ_SECTION_1_HISTORY_2), post_fload(v, 0xc0093cf8, 4));
    const post_real signal_516 = post_mul(v, post_state(v, STATE_EQ_SECTION_1_HISTORY_1), post_fload(v, 0xc0093cf4, 4));
    const post_real signal_517 = post_add(v, signal_508, signal_505);
    uint32_t word_518 = (uint32_t)(post_bits(v, signal_510, 4));
    const post_real signal_520 = post_mul(v, signal_510, post_fload(v, 0xc0093cf0, 4));
    const post_real signal_521 = post_add(v, signal_513, signal_516);
    const post_real signal_524 = post_mul(v, post_state(v, STATE_EQ_SECTION_3_HISTORY_2), post_fload(v, 0xc0093d14, 4));
    const post_real signal_525 = post_add(v, signal_520, signal_517);
    const post_real signal_528 = post_mul(v, post_state(v, STATE_EQ_SECTION_3_HISTORY_1), post_fload(v, 0xc0093d10, 4));
    const post_real signal_531 = post_mul(v, post_state(v, STATE_EQ_SECTION_2_HISTORY_2), post_fload(v, 0xc0093d0c, 4));
    const post_real signal_532 = post_add(v, signal_525, signal_521);
    const post_real signal_535 = post_mul(v, post_state(v, STATE_EQ_SECTION_2_HISTORY_1), post_fload(v, 0xc0093d08, 4));
    const post_real signal_536 = post_add(v, signal_528, signal_524);
    const post_real signal_538 = post_mul(v, signal_532, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    const post_real signal_539 = post_add(v, signal_535, signal_531);
    const post_real signal_542 = post_mul(v, post_state(v, STATE_EQ_SECTION_4_HISTORY_2), post_fload(v, 0xc0093d28, 4));
    uint32_t word_543 = (uint32_t)(post_bits(v, signal_538, 4));
    const bool predicate_554 = within_unit(word_543);
    post_real signal_587;
    uint32_t word_588;
    if (predicate_554) {
        const int predicate_565 = !flushes(word_543);
        post_real signal_573;
        uint32_t word_574;
        if (predicate_565) {
            signal_573 = signal_538;
            word_574 = word_543;
        } else {
            const int predicate_566 = (word_543 == 0x0);
            post_real signal_571;
            uint32_t word_572;
            if (predicate_566) {
                signal_571 = signal_538;
                word_572 = word_543;
            } else {
                (void)(uint32_t)(post_bits(v, signal_538, 4));
                const post_real state_9ce98_570 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                signal_571 = state_9ce98_570;
                word_572 = 0x0;
            }
            signal_573 = signal_571;
            word_574 = word_572;
        }
        signal_587 = signal_573;
        word_588 = word_574;
    } else {
        const int predicate_580 = ((word_543 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_538, 4));
        uint32_t word_584;
        if (predicate_580) {
            uint32_t word_582 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_584 = word_582;
        } else {
            uint32_t word_583 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_584 = word_583;
        }
        const post_real signal_585 = post_from_bits(v, word_584, 4);
        signal_587 = signal_585;
        word_588 = word_584;
    }
    const post_real signal_594 = post_mul(v, signal_587, post_fload(v, 0xc0093d04, 4));
    const post_real signal_595 = post_add(v, signal_539, signal_536);
    const post_real signal_598 = post_mul(v, post_state(v, STATE_EQ_SECTION_4_HISTORY_1), post_fload(v, 0xc0093d24, 4));
    const post_real signal_601 = post_mul(v, post_state(v, STATE_EQ_SECTION_3_HISTORY_2), post_fload(v, 0xc0093d20, 4));
    const post_real signal_602 = post_add(v, signal_595, signal_594);
    const post_real signal_605 = post_mul(v, post_state(v, STATE_EQ_SECTION_3_HISTORY_1), post_fload(v, 0xc0093d1c, 4));
    const post_real signal_606 = post_add(v, signal_598, signal_542);
    const post_real signal_608 = post_mul(v, signal_602, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    const post_real signal_609 = post_add(v, signal_605, signal_601);
    const post_real signal_612 = post_mul(v, post_state(v, STATE_EQ_SECTION_5_HISTORY_2), post_fload(v, 0xc0093d3c, 4));
    uint32_t word_613 = (uint32_t)(post_bits(v, signal_608, 4));
    const bool predicate_624 = within_unit(word_613);
    post_real signal_657;
    uint32_t word_658;
    if (predicate_624) {
        const int predicate_635 = !flushes(word_613);
        post_real signal_643;
        uint32_t word_644;
        if (predicate_635) {
            signal_643 = signal_608;
            word_644 = word_613;
        } else {
            const int predicate_636 = (word_613 == 0x0);
            post_real signal_641;
            uint32_t word_642;
            if (predicate_636) {
                signal_641 = signal_608;
                word_642 = word_613;
            } else {
                (void)(uint32_t)(post_bits(v, signal_608, 4));
                const post_real state_9ce98_640 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                signal_641 = state_9ce98_640;
                word_642 = 0x0;
            }
            signal_643 = signal_641;
            word_644 = word_642;
        }
        signal_657 = signal_643;
        word_658 = word_644;
    } else {
        const int predicate_650 = ((word_613 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_608, 4));
        uint32_t word_654;
        if (predicate_650) {
            uint32_t word_652 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_654 = word_652;
        } else {
            uint32_t word_653 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_654 = word_653;
        }
        const post_real signal_655 = post_from_bits(v, word_654, 4);
        signal_657 = signal_655;
        word_658 = word_654;
    }
    const post_real signal_664 = post_mul(v, signal_657, post_fload(v, 0xc0093d18, 4));
    const post_real signal_665 = post_add(v, signal_609, signal_606);
    const post_real signal_668 = post_mul(v, post_state(v, STATE_EQ_SECTION_5_HISTORY_1), post_fload(v, 0xc0093d38, 4));
    const post_real signal_671 = post_mul(v, post_state(v, STATE_EQ_SECTION_4_HISTORY_2), post_fload(v, 0xc0093d34, 4));
    const post_real signal_672 = post_add(v, signal_665, signal_664);
    const post_real signal_675 = post_mul(v, post_state(v, STATE_EQ_SECTION_4_HISTORY_1), post_fload(v, 0xc0093d30, 4));
    const post_real signal_676 = post_add(v, signal_668, signal_612);
    const post_real signal_678 = post_mul(v, signal_672, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    const post_real signal_679 = post_add(v, signal_675, signal_671);
    const post_real signal_682 = post_mul(v, post_state(v, STATE_EQ_SECTION_6_HISTORY_2), post_fload(v, 0xc0093d50, 4));
    uint32_t word_683 = (uint32_t)(post_bits(v, signal_678, 4));
    const bool predicate_694 = within_unit(word_683);
    post_real signal_727;
    uint32_t word_728;
    if (predicate_694) {
        const int predicate_705 = !flushes(word_683);
        post_real signal_713;
        uint32_t word_714;
        if (predicate_705) {
            signal_713 = signal_678;
            word_714 = word_683;
        } else {
            const int predicate_706 = (word_683 == 0x0);
            post_real signal_711;
            uint32_t word_712;
            if (predicate_706) {
                signal_711 = signal_678;
                word_712 = word_683;
            } else {
                (void)(uint32_t)(post_bits(v, signal_678, 4));
                const post_real state_9ce98_710 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                signal_711 = state_9ce98_710;
                word_712 = 0x0;
            }
            signal_713 = signal_711;
            word_714 = word_712;
        }
        signal_727 = signal_713;
        word_728 = word_714;
    } else {
        const int predicate_720 = ((word_683 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_678, 4));
        uint32_t word_724;
        if (predicate_720) {
            uint32_t word_722 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_724 = word_722;
        } else {
            uint32_t word_723 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_724 = word_723;
        }
        const post_real signal_725 = post_from_bits(v, word_724, 4);
        signal_727 = signal_725;
        word_728 = word_724;
    }
    const post_real signal_734 = post_mul(v, signal_727, post_fload(v, 0xc0093d2c, 4));
    const post_real signal_735 = post_add(v, signal_679, signal_676);
    const post_real signal_738 = post_mul(v, post_state(v, STATE_EQ_SECTION_6_HISTORY_1), post_fload(v, 0xc0093d4c, 4));
    const post_real signal_741 = post_mul(v, post_state(v, STATE_EQ_SECTION_5_HISTORY_2), post_fload(v, 0xc0093d48, 4));
    const post_real signal_742 = post_add(v, signal_735, signal_734);
    const post_real signal_745 = post_mul(v, post_state(v, STATE_EQ_SECTION_5_HISTORY_1), post_fload(v, 0xc0093d44, 4));
    const post_real signal_746 = post_add(v, signal_738, signal_682);
    const post_real signal_748 = post_mul(v, signal_742, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    const post_real signal_751 =
        post_mul(v, post_state(v, STATE_EQ_LOWPASS), post_coefficient(v, PARAMETER_EQ_LPF_CUTOFF));
    const post_real signal_752 = post_add(v, signal_745, signal_741);
    uint32_t word_753 = (uint32_t)(post_bits(v, signal_748, 4));
    const bool predicate_764 = within_unit(word_753);
    post_real signal_797;
    uint32_t word_798;
    if (predicate_764) {
        const int predicate_775 = !flushes(word_753);
        post_real signal_783;
        uint32_t word_784;
        if (predicate_775) {
            signal_783 = signal_748;
            word_784 = word_753;
        } else {
            const int predicate_776 = (word_753 == 0x0);
            post_real signal_781;
            uint32_t word_782;
            if (predicate_776) {
                signal_781 = signal_748;
                word_782 = word_753;
            } else {
                (void)(uint32_t)(post_bits(v, signal_748, 4));
                const post_real state_9ce98_780 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                signal_781 = state_9ce98_780;
                word_782 = 0x0;
            }
            signal_783 = signal_781;
            word_784 = word_782;
        }
        signal_797 = signal_783;
        word_798 = word_784;
    } else {
        const int predicate_790 = ((word_753 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_748, 4));
        uint32_t word_794;
        if (predicate_790) {
            uint32_t word_792 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_794 = word_792;
        } else {
            uint32_t word_793 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_794 = word_793;
        }
        const post_real signal_795 = post_from_bits(v, word_794, 4);
        signal_797 = signal_795;
        word_798 = word_794;
    }
    const post_real signal_804 = post_mul(v, signal_797, post_fload(v, 0xc0093d40, 4));
    const post_real signal_805 = post_add(v, signal_752, signal_746);
    const post_real signal_808 =
        post_mul(v, post_state(v, STATE_EQ_HIGHPASS), post_coefficient(v, PARAMETER_EQ_HPF_CUTOFF));
    const post_real signal_810 = post_sub(v, post_state(v, STATE_EQ_LOWPASS), signal_751);
    const post_real signal_811 = post_add(v, signal_805, signal_804);
    const post_real signal_813 = post_mul(v, signal_502, post_parameter(v, 0x08));
    const post_real signal_815 = post_sub(v, post_state(v, STATE_EQ_HIGHPASS), signal_808);
    const post_real signal_817 = post_mul(v, signal_811, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    dsp_storeState(v, STATE_EQ_SECTION_1_HISTORY_2, (uint32_t)(dsp_stateBits(v, STATE_EQ_SECTION_1_HISTORY_1)), 4);
    dsp_storeState(v, STATE_EQ_SECTION_1_HISTORY_1, word_518, 4);
    dsp_storeState(v, STATE_ENHANCER_PREVIOUS_OUTPUT, word_496, 4);
    uint32_t word_819 = (uint32_t)(post_bits(v, signal_817, 4));
    const bool predicate_830 = within_unit(word_819);
    post_real signal_863;
    uint32_t word_864;
    if (predicate_830) {
        const int predicate_841 = !flushes(word_819);
        post_real signal_849;
        uint32_t word_850;
        if (predicate_841) {
            signal_849 = signal_817;
            word_850 = word_819;
        } else {
            const int predicate_842 = (word_819 == 0x0);
            post_real signal_847;
            uint32_t word_848;
            if (predicate_842) {
                signal_847 = signal_817;
                word_848 = word_819;
            } else {
                (void)(uint32_t)(post_bits(v, signal_817, 4));
                const post_real state_9ce98_846 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
                signal_847 = state_9ce98_846;
                word_848 = 0x0;
            }
            signal_849 = signal_847;
            word_850 = word_848;
        }
        signal_863 = signal_849;
        word_864 = word_850;
    } else {
        const int predicate_856 = ((word_819 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_817, 4));
        uint32_t word_860;
        if (predicate_856) {
            uint32_t word_858 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_860 = word_858;
        } else {
            uint32_t word_859 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_860 = word_859;
        }
        const post_real signal_861 = post_from_bits(v, word_860, 4);
        signal_863 = signal_861;
        word_864 = word_860;
    }
    const post_real signal_870 = post_mul(v, signal_863, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4));
    dsp_storeState(v, STATE_EQ_SECTION_2_HISTORY_2, (uint32_t)(dsp_stateBits(v, STATE_EQ_SECTION_2_HISTORY_1)), 4);
    dsp_storeState(v, STATE_EQ_SECTION_2_HISTORY_1, word_588, 4);
    uint32_t word_872 = (uint32_t)(post_bits(v, signal_870, 4));
    const bool predicate_883 = within_unit(word_872);
    post_real signal_890;
    if (predicate_883) {
        signal_890 = signal_870;
    } else {
        const int predicate_885 = ((word_872 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_870, 4));
        post_real signal_889;
        if (predicate_885) {
            const post_real state_9cea8_887 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_889 = state_9cea8_887;
        } else {
            const post_real state_9ceac_888 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_889 = state_9ceac_888;
        }
        signal_890 = signal_889;
    }
    const post_real signal_896 = post_mul(v, signal_890, post_coefficient(v, PARAMETER_EQ_LPF_CUTOFF));
    dsp_storeState(v, STATE_EQ_SECTION_3_HISTORY_2, (uint32_t)(dsp_stateBits(v, STATE_EQ_SECTION_3_HISTORY_1)), 4);
    dsp_storeState(v, STATE_EQ_SECTION_3_HISTORY_1, word_658, 4);
    const post_real signal_898 = post_add(v, signal_810, signal_896);
    dsp_storeState(v, STATE_EQ_SECTION_4_HISTORY_2, (uint32_t)(dsp_stateBits(v, STATE_EQ_SECTION_4_HISTORY_1)), 4);
    dsp_storeState(v, STATE_EQ_SECTION_4_HISTORY_1, word_728, 4);
    const post_real signal_901 = post_mul(v, signal_898, post_coefficient(v, PARAMETER_EQ_HPF_CUTOFF));
    dsp_storeState(v, STATE_EQ_LOWPASS, (uint32_t)(post_bits(v, signal_898, 4)), 4);
    uint32_t word_903 = (uint32_t)(dsp_stateBits(v, STATE_EQ_LOWPASS));
    if (!!flushes(word_903)) {
        if (!(word_903 == 0x0)) {
            dsp_storeState(v, STATE_EQ_LOWPASS, 0x0, 4);
        }
    }
    const post_real signal_926 = post_add(v, signal_901, signal_815);
    dsp_storeState(v, STATE_EQ_SECTION_5_HISTORY_2, (uint32_t)(dsp_stateBits(v, STATE_EQ_SECTION_5_HISTORY_1)), 4);
    dsp_storeState(v, STATE_EQ_SECTION_5_HISTORY_1, word_798, 4);
    const post_real signal_929 = post_sub(v, post_state(v, STATE_EQ_LOWPASS), signal_926);
    dsp_storeState(v, STATE_EQ_HIGHPASS, (uint32_t)(post_bits(v, signal_926, 4)), 4);
    uint32_t word_931 = (uint32_t)(dsp_stateBits(v, STATE_EQ_HIGHPASS));
    if (!!flushes(word_931)) {
        if (!(word_931 == 0x0)) {
            dsp_storeState(v, STATE_EQ_HIGHPASS, 0x0, 4);
        }
    }
    uint32_t word_954 = (uint32_t)(post_bits(v, signal_929, 4));
    const bool predicate_965 = within_unit(word_954);
    post_real signal_972;
    if (predicate_965) {
        signal_972 = signal_929;
    } else {
        const int predicate_967 = ((word_954 & 0x80000000) != 0x0);
        (void)(uint32_t)(post_bits(v, signal_929, 4));
        post_real signal_971;
        if (predicate_967) {
            const post_real state_9cea8_969 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4);
            signal_971 = state_9cea8_969;
        } else {
            const post_real state_9ceac_970 = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4);
            signal_971 = state_9ceac_970;
        }
        signal_972 = signal_971;
    }
    const post_real signal_978 = post_mul(v, signal_972, post_parameter(v, 0x4b));
    dsp_storeState(v, STATE_EQ_SECTION_6_HISTORY_2, (uint32_t)(dsp_stateBits(v, STATE_EQ_SECTION_6_HISTORY_1)), 4);
    dsp_storeState(v, STATE_EQ_SECTION_6_HISTORY_1, word_864, 4);
    uint32_t word_983 =
        (uint32_t)(post_bits(v, post_mul(v, post_add(v, signal_813, signal_978), post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cebcu), 4)), 4));
    const bool predicate_994 = within_unit(word_983);
    uint32_t word_1001;
    if (predicate_994) {
        word_1001 = word_983;
    } else {
        const int predicate_996 = ((word_983 & 0x80000000) != 0x0);
        uint32_t word_999;
        if (predicate_996) {
            uint32_t word_997 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
            word_999 = word_997;
        } else {
            uint32_t word_998 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
            word_999 = word_998;
        }
        word_1001 = word_999;
    }
    uint32_t word_1012 = (uint32_t)(post_bits(v,
                                            post_add(v,
                                                   post_mul(v,
                                                          post_sub(v, post_state(v, STATE_FINAL_HIGHPASS_INPUT),
                                                                 post_state(v, STATE_FINAL_HIGHPASS_HISTORY)),
                                                          post_fload(v, 0xc0093db4, 4)),
                                                   post_state(v, STATE_FINAL_HIGHPASS_HISTORY)),
                                            4));
    const int predicate_1023 = !flushes(word_1012);
    uint32_t word_1025;
    if (predicate_1023) {
        word_1025 = word_1012;
    } else {
        uint32_t word_1024 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4));
        word_1025 = word_1024;
    }
    const post_real signal_1028 = post_sub(v, post_state(v, STATE_FINAL_HIGHPASS_INPUT), post_from_bits(v, word_1025, 4));
    dsp_storeState(v, STATE_FINAL_HIGHPASS_HISTORY, word_1025, 4);
    uint32_t word_1029 = (uint32_t)(post_bits(v, signal_1028, 4));
    uint32_t word_1030 = (word_1029 - 0x3f800000);
    const int predicate_1031 = (word_1029 < 0x3f800000);
    const int predicate_1036 = ((((word_1029 ^ 0x3f800000) & (word_1029 ^ word_1030)) & 0x80000000) != 0x0);
    const int predicate_1039 = ((word_1030 & 0x80000000) != 0x0);
    const int predicate_1040 = !predicate_1031;
    uint32_t word_1048;
    if (predicate_1040) {
        const int predicate_1041 = !predicate_1036;
        uint32_t word_1046;
        if (predicate_1041) {
            uint32_t word_1044;
            if (predicate_1039) {
                uint32_t word_1042 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009cea8u), 4));
                word_1044 = word_1042;
            } else {
                uint32_t word_1043 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ceacu), 4));
                word_1044 = word_1043;
            }
            word_1046 = word_1044;
        } else {
            word_1046 = word_1029;
        }
        word_1048 = word_1046;
    } else {
        word_1048 = word_1029;
    }
    const post_real signal_1051 = post_mul(v, post_from_bits(v, word_1048, 4), post_parameter(v, 0x05));
    dsp_storeState(v, STATE_FINAL_HIGHPASS_INPUT, word_1001, 4);
    return signal_1051;
}
