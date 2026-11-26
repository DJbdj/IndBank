import { api } from '@/services/http';
import type { ProfileFull } from '@/types/api';

/** 个人资料接口（接口清单 §3.2，FR-PROF-01/02/03） */
export const profileApi = {
  get: () => api.get<ProfileFull>('/v1/profile'),

  /** 非关键资料；手机号修改须附 login_password（后端验证并留痕） */
  put: (body: {
    email?: string;
    address?: string;
    occupation?: string;
    phone?: string;
    login_password?: string;
  }) => api.put<{ updated: boolean; phone_changed: boolean }>('/v1/profile', body),

  /** 实名变更申请（P2，走审核；通过前保留原信息） */
  realnameChange: (body: {
    new_real_name: string;
    new_id_card: string;
    reason: string;
    proof_description: string;
  }) => api.post<{ submitted: boolean; status: string }>('/v1/profile/realname-change', body),
};