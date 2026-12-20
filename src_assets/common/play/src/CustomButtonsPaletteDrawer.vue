<template>
  <!-- Docked Quick Widget Palette Panel -->
  <div class="cb-palette-docked">
    <div class="cb-palette-bar">
      <div class="cb-palette-tabs">
        <button
          v-for="g in paletteGroups"
          :key="g.id"
          type="button"
          class="cb-seg-btn"
          :class="{ active: activePaletteGroup === g.id }"
          @click="activePaletteGroup = g.id"
        >
          {{ $t(g.labelKey) }}
        </button>
      </div>
      <button type="button" class="cb-tbtn cb-tbtn-accent" @click="emit('add-blank')">
        <Plus :size="12" />
        <span>{{ $t('play.custom_blank_btn') }}</span>
      </button>
    </div>

    <div class="cb-palette-grid">
      <button
        v-for="(tpl, idx) in currentPaletteItems"
        :key="`${activePaletteGroup}_${idx}`"
        type="button"
        class="cb-pal-chip"
        :title="tpl.hint ? `${tpl.label} · ${tpl.hint}` : tpl.label"
        @click="emit('add-template', tpl)"
      >
        <span>{{ tpl.label }}</span>
        <span v-if="tpl.hint" class="cb-pal-hint">{{ tpl.hint }}</span>
        <span v-if="tpl.trigger === 'toggle'" class="cb-pal-tag">锁</span>
        <span v-else-if="tpl.trigger === 'hold'" class="cb-pal-tag">按</span>
        <span v-else-if="tpl.trigger === 'switcher'" class="cb-pal-tag">切</span>
        <span v-else-if="tpl.type === 'macro'" class="cb-pal-tag">宏</span>
      </button>
    </div>
  </div>
</template>

<script setup>
import { computed, ref, watch } from 'vue';
import { Plus } from 'lucide-vue-next';
import { getWidgetPaletteGroupsForPlatform } from './custom_buttons.js';

const props = defineProps({
  hostPlatform: { type: String, default: '' },
});

const emit = defineEmits(['add-blank', 'add-template']);

const paletteGroups = computed(() => getWidgetPaletteGroupsForPlatform(props.hostPlatform));
const activePaletteGroup = ref(paletteGroups.value[0]?.id || '');

watch(
  paletteGroups,
  (groups) => {
    if (!groups.some((g) => g.id === activePaletteGroup.value)) {
      activePaletteGroup.value = groups[0]?.id || '';
    }
  },
  { immediate: true }
);

const currentPaletteItems = computed(() => {
  const g = paletteGroups.value.find((item) => item.id === activePaletteGroup.value);
  return g ? g.items : [];
});
</script>

<style scoped>
.cb-palette-docked {
  display: flex;
  flex-direction: column;
  gap: 10px;
}

.cb-palette-bar {
  display: flex;
  align-items: flex-start;
  justify-content: space-between;
  gap: 8px;
  flex-wrap: wrap;
}

.cb-palette-tabs {
  display: flex;
  flex-wrap: wrap;
  gap: 4px;
  flex: 1;
}

.cb-palette-grid {
  display: flex;
  flex-wrap: wrap;
  gap: 6px;
}

.cb-pal-chip {
  display: inline-flex;
  align-items: center;
  gap: 4px;
  padding: 6px 10px;
  border-radius: 9px;
  border: 1px solid rgba(255, 255, 255, 0.16);
  background: rgba(255, 255, 255, 0.08);
  color: #f8fafc;
  font-size: 12px;
  font-weight: 600;
  cursor: pointer;
  transition: background-color 120ms ease, border-color 120ms ease;
}

.cb-pal-chip:hover {
  background: var(--play-accent-soft);
  border-color: var(--play-accent-border);
}

.cb-pal-hint {
  font-size: 10.5px;
  font-weight: 400;
  color: var(--play-text-muted);
}

.cb-pal-tag {
  font-size: 9px;
  padding: 1px 4px;
  border-radius: 4px;
  background: var(--play-accent-soft);
  color: var(--play-accent-text);
}
</style>
