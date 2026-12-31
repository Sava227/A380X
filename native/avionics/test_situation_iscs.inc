/* SPDX-License-Identifier: GPL-3.0-or-later
 * The left half of the ISCS page STARTUP / SITUATIONS (a380x_iscs_situations.inc) in the real window code: every button pressed.
 * Included by test_efb_render.c, whose window and folder it uses; the files are those of test_situation_stand_in.h. */
static void iscs_show(int tab);
static void iscs_press(float x, float y) { iscs_show(0); a380x_iscs_click(x, y); sit_test_frame(0.02); iscs_show(0); }
static void iscs_row(int row) { iscs_press(300, 838 - 20 * row); }
static void iscs_twice(float x, float y) { iscs_press(x, y); assert(has_label("SURE?")); iscs_press(x, y); }
static void test_iscs_situations(void)
{
    int i;
    sit_status("Loaded: EGLL-OMDB FL330 23DEC 2135. Thrust levers at CL. Your own throttle has not moved: put it there too");
    iscs_show(0);
    assert(has_label("AUTOSAVE 2  EGLL-OMDB") && has_label("FL330") && has_label("3400 FT") && has_label("GND") && has_label("BEFORE LOADING")
        && !has_label("Old one  KJFK-LFPG"));
    assert(has_label("Loaded: EGLL-OMDB FL330 23DEC 2135. Thrust") && has_label("levers at CL. Your own throttle has not moved:") && has_label("put it there too"));
    sit_status("Not saved: WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW. The disk is full or the folder cannot be written"); iscs_show(0);
    assert(has_label("Not saved:") && has_label("WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW. The disk") && has_label("is full or the folder cannot be written"));
    sit_status("Loaded: EGLL-OMDB FL330 23DEC 2135. Thrust levers at CL. Your own throttle has not moved: put it there too. Autopilot off: "
               "the file is from another version"); iscs_show(0);
    assert(has_label("put it there too"));                                     /* the next sentence would not end on the page */
    iscs_press(218, 672); iscs_press(330, 672); iscs_press(450, 672);          /* no file is chosen: nothing happens */
    assert(!has_label("SURE?") && !sit_loading() && sit.entries == 9);
    iscs_row(0); iscs_twice(218, 672);
    assert(sit_loading() && !sit.cockpit && !strcmp(sit.loading, "AUTOSAVE 2") && has_label("Loading AUTOSAVE 2: waiting for the scenery"));
    sit.loading[0] = 0; iscs_press(218, 672); iscs_press(218, 672); iscs_press(415, 643); iscs_press(415, 643); iscs_press(250, 643);
    assert(!sit.loading[0] && sit.entries == 9 && !has_label("SURE?"));       /* one load at a time, and nothing is saved meanwhile */
    snprintf(sit.loading, sizeof sit.loading, "AUTOSAVE 2"); sit_test_frame(2.1); iscs_show(0);
    assert(!sit_loading() && has_label("Loaded: AUTOSAVE 2"));
    iscs_row(5); iscs_press(330, 672); iscs_press(330, 672); assert(!has_label("SURE?") && !sit_loading());   /* saved in the air: never the cockpit alone */
    iscs_press(218, 672); assert(has_label("X-Plane starts that flight. The present one is") && has_label("saved first as BEFORE LOADING, if it has a") && has_label("flight plan or was in the air"));
    iscs_row(7); iscs_twice(330, 672);
    assert(sit_loading() && sit.cockpit && !strcmp(sit.loading, "Gate B12")); sit_test_frame(2.1);
    iscs_press(330, 672); assert(has_label("Switches, systems, flight plan and autopilot") && has_label("as in the file. The aircraft stays where it is"));
    iscs_row(6); iscs_press(450, 672); iscs_row(5); iscs_press(450, 672);     /* another file in between: asked again */
    assert(sit.entries == 9 && has_label("SURE?") && has_label("This file will be deleted"));
    iscs_press(450, 672);
    assert(sit.entries == 8 && !sit_exists(sit.job.folder, "EGLL-OMDB FL330 23DEC 2135") && has_label("Deleted: EGLL-OMDB FL330 23DEC 2135")
        && has_label("Old one  KJFK-LFPG"));
    iscs_press(450, 672); iscs_press(450, 672); assert(sit.entries == 8);     /* the chosen file is gone, so nothing is chosen */
    iscs_row(1); iscs_press(450, 672); assert(has_label("This is an automatic file. It will be written")); iscs_row(6);
    iscs_press(250, 643);                                                      /* SAVE NOW: one line more, the chosen file stays chosen */
    assert(sit.entries == 9 && has_label("EGLL-OMDB FL330 24DEC 1209") && !strncmp(sit.status, "Saved: EGLL-OMDB", 16) && iscs_sit_row == 7);
    iscs_press(478, 867); assert(has_label("Old one  KJFK-LFPG") && !has_label("AUTOSAVE 2  EGLL-OMDB"));
    iscs_press(478, 867); assert(has_label("Old one  KJFK-LFPG"));            /* no further page */
    iscs_row(0); iscs_twice(218, 672); assert(!strcmp(sit.loading, "Old one")); sit_test_frame(2.1);
    iscs_press(440, 867); assert(has_label("AUTOSAVE 2  EGLL-OMDB"));
    iscs_twice(415, 643); assert(sit_loading() && !strcmp(sit.loading, "AUTOSAVE 2")); sit_test_frame(2.1);         /* CONTINUE LAST */
    sit.loading[0] = 0; efb_window_menu_callback(NULL, (void *)1); assert(sit_loading() && !strcmp(sit.loading, "AUTOSAVE 2")); sit_test_frame(2.1);
    iscs_press(456, 608); assert(!sit_minutes() && has_label("Automatic saving is off"));
    iscs_press(255, 571); assert(!sit_minutes());                              /* the time can be set while it is off */
    iscs_press(456, 608); assert(sit_minutes() == 5 && has_label("The flight is saved every 5 minutes"));
    iscs_press(494, 571); assert(sit_minutes() == 20); iscs_press(176, 571); assert(sit_minutes() == 1 && has_label("The flight is saved every minute"));
    while (sit.entries) { sit_ask_delete(0); sit_test_frame(0.02); }
    iscs_show(0); assert(has_label("NOTHING SAVED YET"));
    sit.loading[0] = 0;
    for (i = 0; i < 9; ++i) { iscs_row(i); iscs_press(218, 672); iscs_press(218, 672); iscs_press(415, 643); iscs_press(415, 643); }
    assert(!sit.loading[0] && !sit_loading());
    sit.rev = 0; iscs_show(0); assert(has_label("READING THE FILES"));         /* the folder has not been read yet: do not say it is empty */
    iscs_press(250, 643); assert(sit.entries == 1);                            /* and the first one again */
    sit_test_file("A long name instead of its route", 1798113600, "from=EGLL\nto=OMDB\nground=0\nalt_ft=33012\nstd=1\n"); sit_test_list(); iscs_show(0);
    assert(has_label("A long name instead of its ") && has_label("FL330"));
    while (sit.entries) { sit_ask_delete(0); sit_test_frame(0.02); }
    rmdir(sit.job.folder);
}
