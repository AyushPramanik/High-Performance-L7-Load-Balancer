import http from 'k6/http';
import { check } from 'k6';
export const options = {
  vus: 16,
  duration: '30s',
  thresholds: { http_req_failed: ['rate<0.01'], checks: ['rate>0.99'] },
};
export default function () {
  const response = http.get(`${__ENV.TARGET || 'http://127.0.0.1:8080'}/hello`);
  check(response, { 'HTTP 200': (r) => r.status === 200 });
}
