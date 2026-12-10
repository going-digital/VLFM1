typedef struct fmpm_internal_voice fmpm_internal_page[FMPM_INTERNAL_GROUP_SIZE];
_Static_assert(sizeof(struct fmpm_internal_voice) == 284, "Internal slot format");
_Static_assert(FMPM_INTERNAL_GROUPS == 7 && sizeof(fmpm_internal_page) <= PLAT_STORE_MAX,
               "Internal A/B storage map");

static const struct fmpm_internal_voice *fmpm_internal_groups[FMPM_INTERNAL_GROUPS];
#ifdef PLAT_HOST
static fmpm_internal_page fmpm_internal_host_pages[FMPM_INTERNAL_GROUPS];
#endif
static struct fmpm_internal_voice fmpm_internal_draft;

static const struct fmpm_internal_voice *fmpm_load_internal_group(unsigned group)
{
    unsigned object = OBJ_INTERNAL_FIRST + group;
#ifdef PLAT_HOST
    struct fmpm_internal_voice *page = fmpm_internal_host_pages[group];
    return plat_store_size(object) == sizeof(fmpm_internal_page) &&
           plat_store_load(object, page, sizeof(fmpm_internal_page)) == sizeof(fmpm_internal_page) ? page : NULL;
#else
    return (const struct fmpm_internal_voice *)app_custom_store_view(object, sizeof(fmpm_internal_page));
#endif
}

static bool fmpm_commit_internal(unsigned slot, const struct fmpm_internal_voice *voice)
{
    unsigned group = slot / FMPM_INTERNAL_GROUP_SIZE;
    static PLAT_POOL fmpm_internal_page page;
    if (fmpm_internal_groups[group])
        memcpy(page, fmpm_internal_groups[group], sizeof(page));
    else
        memset(page, 0, sizeof(page));
    unsigned index = slot % FMPM_INTERNAL_GROUP_SIZE;
    if (!memcmp(&page[index], voice, sizeof(*voice)))
        return true;
    page[index] = *voice;
    if (plat_store_save(OBJ_INTERNAL_FIRST + group, page, sizeof(page)) != 0)
        return false;
    uint32_t lock = plat_lock();
    const struct fmpm_internal_voice *committed = fmpm_load_internal_group(group);
    if (committed)
        fmpm_internal_groups[group] = committed;
    plat_unlock(lock);
    return committed != NULL;
}

static void fmpm_save_internal(void)
{
    bool saved = fmpm_commit_internal(fmpm_editor.slot, &fmpm_internal_draft);
    uint32_t lock = plat_lock();
    if (saved) {
        fmpm_editor.changed = false;
        fmpm_editor.preview_pending = false;
    }
    fmpm_editor.save_result = saved ? FMPM_SAVE_OK : FMPM_SAVE_FAILED;
    fmpm_editor.phase = saved ? VOICE_EDITOR_RECALLING :
        fmpm_editor.copy ? VOICE_EDITOR_DESTINATION : fmpm_editor.return_phase;
    if (!saved)
        fmpm_editor.exit_after_save = false;
    fmpm_ui.internal_save = true;
    fmpm_ui.custom_result = fmpm_editor.save_result;
    fmpm_ui.redraw = true;
    plat_unlock(lock);
}
