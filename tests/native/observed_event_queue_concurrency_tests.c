#define _POSIX_C_SOURCE 200809L
#include "observed_event_pipeline.h"

#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STRESS_EVENTS 200000u
#define QUEUE_RECORDS 128u
#define TEST_SESSION 0x51A55u
#define TEST_UTC 133801234560000000ULL

typedef struct stress_context {
    uint64_t handle;
    atomic_bool failed;
} stress_context;

static ai_observed_event make_event(uint64_t sequence) {
    ai_observed_event event;
    memset(&event, 0, sizeof(event));
    event.schema_version = AI_OBSERVED_EVENT_SCHEMA_VERSION;
    event.kind = AI_EVENT_PROCESS_START;
    event.source = AI_EVENT_SOURCE_PROCESS_ETW;
    event.source_session_id = TEST_SESSION;
    event.source_event_id = sequence;
    event.source_sequence = sequence;
    event.observed_utc_100ns = TEST_UTC + sequence;
    event.observed_qpc = 500000u + sequence;
    event.pid = 4242u;
    event.process_creation_time_100ns = 123456789u;
    event.attribution = AI_EVENT_ATTRIBUTION_VERIFIED;
    event.payload_type = AI_EVENT_PAYLOAD_NONE;
    return event;
}

static void *producer_main(void *opaque) {
    stress_context *context = (stress_context *)opaque;
    for (uint64_t sequence = 1u; sequence <= STRESS_EVENTS; ++sequence) {
        const ai_observed_event event = make_event(sequence);
        for (;;) {
            const ai_event_queue_status status = ai_event_pipeline_push(
                context->handle, &event, NULL, 0u
            );
            if (status == AI_EVENT_QUEUE_OK) {
                if (event_count != 1u || payload_bytes != 0u) {
                    atomic_store_explicit(&context->failed, true, memory_order_release);
                    return NULL;
                }
                break;
            }
            if (status != AI_EVENT_QUEUE_FULL) {
                atomic_store_explicit(&context->failed, true, memory_order_release);
                return NULL;
            }
            if (atomic_load_explicit(&context->failed, memory_order_acquire)) return NULL;
            (void)sched_yield();
        }
    }
    return NULL;
}

static void *consumer_main(void *opaque) {
    stress_context *context = (stress_context *)opaque;
    for (uint64_t expected = 1u; expected <= STRESS_EVENTS; ++expected) {
        ai_observed_event event;
        size_t payload_length = 0u;
        for (;;) {
            size_t event_count = 0u;
            size_t payload_bytes = 0u;
            const ai_event_queue_status status = ai_event_pipeline_pop_batch(
                context->handle, &event, 1u, NULL, 0u, &event_count, &payload_bytes
            );
            if (status == AI_EVENT_QUEUE_OK) break;
            if (status != AI_EVENT_QUEUE_EMPTY) {
                atomic_store_explicit(&context->failed, true, memory_order_release);
                return NULL;
            }
            if (atomic_load_explicit(&context->failed, memory_order_acquire)) return NULL;
            ai_event_queue_metrics metrics;
            if (ai_event_pipeline_get_metrics(context->handle, &metrics) != AI_EVENT_PIPELINE_OK) {
                atomic_store_explicit(&context->failed, true, memory_order_release);
                return NULL;
            }
            if (metrics.queued_records > QUEUE_RECORDS
                || metrics.queued_bytes > QUEUE_RECORDS * sizeof(ai_observed_event)) {
                atomic_store_explicit(&context->failed, true, memory_order_release);
                return NULL;
            }
            (void)sched_yield();
        }
        if (payload_length != 0u || event.source_sequence != expected
            || event.pid != 4242u
            || event.process_creation_time_100ns != 123456789u) {
            atomic_store_explicit(&context->failed, true, memory_order_release);
            return NULL;
        }
    }
    return NULL;
}

int main(void) {
    uint32_t create_status = 0u;
    const uint64_t handle = ai_event_pipeline_create(
        AI_EVENT_SOURCE_PROCESS_ETW,
        TEST_SESSION,
        QUEUE_RECORDS,
        QUEUE_RECORDS * (uint32_t)sizeof(ai_observed_event),
        &create_status
    );
    if (handle == 0u || create_status != AI_EVENT_PIPELINE_OK) {
        fprintf(stderr, "pipeline create failed: %u\\n", (unsigned)create_status);
        return 1;
    }

    stress_context context = { .handle = handle };
    atomic_init(&context.failed, false);
    pthread_t producer;
    pthread_t consumer;
    if (pthread_create(&producer, NULL, producer_main, &context) != 0) {
        (void)ai_event_pipeline_destroy(handle);
        return 2;
    }
    if (pthread_create(&consumer, NULL, consumer_main, &context) != 0) {
        atomic_store_explicit(&context.failed, true, memory_order_release);
        (void)pthread_join(producer, NULL);
        (void)ai_event_pipeline_destroy(handle);
        return 3;
    }
    (void)pthread_join(producer, NULL);
    (void)pthread_join(consumer, NULL);

    if (atomic_load_explicit(&context.failed, memory_order_acquire)) {
        (void)ai_event_pipeline_destroy(handle);
        fputs("SPSC bridge stress test failed.\\n", stderr);
        return 4;
    }
    ai_event_queue_metrics metrics;
    if (ai_event_pipeline_get_metrics(handle, &metrics) != AI_EVENT_PIPELINE_OK) {
        (void)ai_event_pipeline_destroy(handle);
        fputs("SPSC bridge metrics lookup failed.\\n", stderr);
        return 5;
    }
    if (metrics.queued_records != 0u || metrics.queued_bytes != 0u
        || metrics.high_water_records > QUEUE_RECORDS
        || metrics.high_water_bytes > QUEUE_RECORDS * sizeof(ai_observed_event)) {
        (void)ai_event_pipeline_destroy(handle);
        fputs("SPSC bridge final metrics are inconsistent.\\n", stderr);
        return 6;
    }
    if (ai_event_pipeline_destroy(handle) != AI_EVENT_PIPELINE_OK) {
        fputs("SPSC bridge teardown failed.\\n", stderr);
        return 7;
    }
    puts("Opaque event-pipeline SPSC stress passed (200000 records).");
    return 0;
}
