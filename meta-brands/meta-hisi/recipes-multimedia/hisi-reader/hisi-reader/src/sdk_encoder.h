/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_SDK_ENCODER_H
#define HIDVB_SDK_ENCODER_H
struct reader_session;
void reader_board_identity(int reader_fd);
void reader_encoder_poll(unsigned int decoder, int fd, struct reader_session *session);
void reader_encoder_detach(struct reader_session *session);
#endif
